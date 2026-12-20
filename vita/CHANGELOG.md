# Vita build changelog

What each graphics test changed. The build logs only its number
(`build: graphics test N`, from `PortableKit/host/platform/vita_build.hpp`); this file
holds the rest. Newest first.

## Test 297 (0x08A64400 captured for its rewrite; collision callbacks counted)

Made on test 296.

- **Test 296's result** (log 2f25631f), share of the frame with callees, map / battle: 0x08B37604 17.3% /
  9.6%; of that 0x08A64400 10.6% / 5.2% (18.5% stalled on data, 111k instructions a call) and 0x08B3526C
  2.5% / 1.4%; the other six callees under 1%. 0x08A64400 is the next rewrite (PLAN_CORES.md, item 1). The
  six small slots are taken out; 0x08B37604 and 0x08A64400 keep theirs.
- **Overlay state capture.** An overlay imports nothing, so CorpusHostApi gains capture_state and switch_on
  (corpus ABI 10; every overlay is regenerated). vita/apply_capture.py wraps each function listed in
  vita/capture_functions.txt (now 0x08A64400, battle overlay) so its entry passes the context to the host;
  stall_watchdog.cpp writes calls 1000 and 3000 of each scene (the count restarts after two seconds without
  a call), at most six files, as ux0:data/D012/state_08A64400_N.bin. Each one is a short freeze.
- **switch_on(id)**: the module's way to read a setting; id 0 is "Hand-written" (d012_camera.cpp). Used by
  the rewrite that follows.
- **difftest** builds the main corpus and the battle overlay's as one library, so the captured states can
  be replayed here.
- **[collision] line**: calls a frame of the three hand-written collision queries (0x0889BEB0, 0x0889C708,
  0x0889CF04) and how many pass a callback, for plan.md's collision item. Removed once read.
- apply_capture.py and apply_pmu_bracket.py find the entry-id case anywhere in the unit (a function already
  wrapped by the other script was missed).

## Test 296 (swing bones finished and its check taken out; 0x08B37604 split by its callees)

Made on test 295.

- **Test 295's result** (log f055172a): the check compared 11,170 calls over a world map and a replay battle,
  0 different (69 not compared: the generated code cut off by the call depth limit). The rewrite of
  0x0880EA20 stays; it is finished.
- **Taken out**, all of it measuring or checking for swing bones and of no further use: the check
  (native_0880EA20_check, its runtime hook, the "Check: swing bones" setting), the [swing] and [swing-check]
  log lines and their counters, the [objects] line and d012_object_tally.hpp (test 288; it printed nothing
  since its hook went in 291), the VFPU file's trace and per-helper ("lean", test 291's stiff capes) modes,
  and the performance-counter slots for 0x0880EA20 and 0x0883C2E8. The capture helper (d012_capture.hpp)
  stays for the next rewrite's check. Every captured state (58) replays identically on the PC after the
  change, with the rewrite running (20 us a call against 34 us for the generated code, host -O1).
- Settings files keep working: the removed setting is taken out of vita_settings.ini at the next start.
- **0x08B37604 is the battle overlay's, not the menu overlay's.** The world map runs with the battle overlay
  installed (test 295's log: "installed battle", then the world map); in the menu overlay that address is a
  return point inside another function, so the earlier reading of it (132 functions, about 4,250
  instructions) was of the wrong code. In the battle overlay it is a per-character update (5-6 calls a frame
  on the map, 2 in a battle), with a static subtree of 1,226 functions and about 68,700 instructions: too
  large to rewrite whole. Its eight largest callees get [pmu-fn] slots to find the subtree that holds the
  time: 0x08A64400, 0x08B3526C, 0x08ACC874, 0x08B39024, 0x08B36D2C, 0x08B39630, 0x08A6307C (battle
  overlay) and 0x08831360 (main program).
- vita/apply_pmu_bracket.py: a line of vita/pmu_functions.txt can name an overlay ("0x08B37604 battle"); the
  slot is then placed in that overlay only (overlays share their load address). Checked on the battle overlay
  recompiled here: all 8 battle slots placed; none in the menu overlay.
- The plan's order (PLAN_CORES.md, the user): the game code rewrites first, then the display-list bypass.

## Test 295 (swing bones: the check no longer compares cut-off runs)

Made on test 294.

- **Test 294's result** (log and swing_check files, 2 captures): the rewrite gave the same result both times
  on the Vita. The generated code did not reach its return inside the check either time (v0 0x200, v1
  0x09AF0000; nodes from 7 on and from 10 on left as they were): the runtime's chain of calls stops at depth
  48, so when 0x0880EA20 is entered deep in a chain the generated code is cut off partway and the game goes
  on with it afterwards. The check compared that half-done result with the rewrite's finished one. Its
  second run differed too, from a slot of the frame below sp that the game's code reads before writing it,
  which the cut-off first run had left changed. The captures replay identically here (the full run).
- The check now counts such calls apart ("not compared" in the [swing-check] line) and compares only the
  calls the generated code finished. The second runs and swing_check_N.bin are gone.
- The [swing] line no longer lists "first frame" and "node not initialized" (covered since 291).

## Test 294 (swing bones: the Vita's own check results written out; build scripts)

Made on test 293.

- **Test 293's result** (log 64af0837): 14,120 calls checked, 162 different (1.1%), first at node 7's x
  (byte 2576). The cape looks the same as the game's with everything on; the user's comparison of the real
  291, the Vita store version and PPSSPP shows the game's cape never wraps around the body. What is left is
  the 1.1% that differs bit for bit, which replays can't have.
- **The captures already hold every register** (VFPU and its control registers included: 212 words), and
  they still give identical results here. So on a difference the check now also runs both ways a second
  time from the same start, and writes ux0:data/D012/swing_check_N.bin beside state_0880EA20_N.bin: the
  regions the call writes, what they held before, the rewrite's and the generated code's results from both
  runs, and the return values. That says which side differs on the Vita from what it gives here, and whether
  either side gives something else on a second run from the same start (something changing what the call
  reads while it runs).
- **Build scripts** (no change to the game): build.bat and update-d012-build-lines.bat copy the source into
  Ubuntu by content and give changed files the current time. They kept the package's file dates before, so
  an older package built after a newer one kept the newer one's compiled code (290 and 291 rebuilt after 293
  both said 293). The update script also deletes its build folder when the test number changes, says which
  package and test it builds, and deletes the old VPK beside it first.

## Test 293 (swing bones: the VFPU registers at the return as the game's code leaves them)

Made on test 292.

- **Test 292's result** (log c032e734): 8,190 calls checked against the generated code, 27 different
  (0.3%), each first at node 6's x (byte 2208 of what the call writes). The two states captured give
  identical results here, on the PC and in an ARM emulator in the Vita's float modes (flush to zero,
  default NaN), the generated code with and without the sub-natives, and with the stack below the frame
  filled with junk. So those 27 come from something a captured state doesn't hold: most likely another
  thread writing what 0x0880EA20 reads between the check's two runs. A difference that rare can't make the
  cape stiff every frame.
- **The registers at the return**: since 291 the rewrite left the VFPU registers as they were at the
  entry, where the generated code leaves its last values; if later game code reads them, that matches a
  cape wrong all the time and a check (which compares memory) that sees almost nothing. This build keeps one
  VFPU file for the whole call again, copied in and back (d012_vfpu_local.hpp; D012_VF_LEAN gives 291's).
  Host instructions a call: 1,118k (capture 1), against 772k lean and 2,911k generated. Identical on the 52
  states and the two from 292.
- The user's report on 292: with "Check: swing bones" on the cape still looked wrong, although the
  generated code's result was the one kept. In 292 the check ran the generated 0x0880EA20 with the hand-
  written 0x0880CAB4, 0x0880D370 and 0x0880C838 still hooked inside it, and those (291's way) left the VFPU
  registers untouched too. In 291, swing bones off turned all of them off and the cape was right. Both fit
  the registers as the cause.
- The check now runs the generated code alone: the three hand-written pieces stay out while it runs
  (g_swing_checking).
- "Check: swing bones" is on at every start, as in 292.
- A REGENERATION.
- **The test:** a battle. Turn the character around a few times with the check on (15 s), then turn the
  check off and turn around again (15 s): does the cape wrap the body as with swing bones off? Send the
  log.

## Test 292 (check build: is the swing rewrite what the game computes in play?)

Made on test 291.

- **Test 291's result** (log 8ec3ba4c): coverage complete (every call whole by hand on the map and in
  battle, the paused frames aside), fps higher, but capes look wrong with "Hand-written: swing bones" on:
  turning, the cape doesn't wrap the body, it moves like cardboard; off, it's right. Test 286 (contact and
  settling handed back to the generated code, the full VFPU register file kept) looked right. All 52 states
  are identical in difftest, so play reaches something they don't: either a path computed differently
  (most likely the contact paths, new in 291, which is what wraps the cape round the body), or the VFPU
  registers at the return, which 291 no longer sets as the generated code does.
- **"Check: swing bones"** (Settings, Developer; on by default in this build, back on at every start):
  every call covered runs the rewrite, keeps what it wrote, puts the memory back, runs the generated code,
  and compares (the nodes, C+48's vectors, C+60/61, the gust slots and rand, each node's bone matrix, v0,
  v1). The generated code's result is the one kept, so the cape should look right. The [swing-check] line
  gives the calls checked, how many differed, and the byte of the first difference; the first two calls
  that differ are captured (ux0:data/D012/state_0880EA20_N.bin, the whole RAM: a few seconds each) for
  difftest --state here.
  - Differences counted, cape right: a path computed differently; the captured states find it.
  - No differences, cape right: the VFPU registers at the return (the generated code sets them in this
    build).
- From now on every rewrite comes with such a check, on in the build that brings it (the standing rule in
  vita/natives/PLAN_CORES.md).
- Slower than 291 while the check is on (both run). A REGENERATION.
- **The test:** in a battle, turn the character around a few times with swing bones on, for 30 s. Send
  the log and the state_0880EA20_*.bin files from ux0:data/D012/ (they hold game RAM: they stay with us).

## Test 291 (0x0880EA20 finished for what play reaches; measuring cut back)

Made on test 290.

- **Test 290's result** (log 584e3479; world map 76-238 s): the overlay slots measure. 0x08B37604 (the menu
  overlay's object class, method +24, six objects) is 16.1% of the frame with its callees (16.2% stalled,
  177k instructions a call): the largest piece left. 0x0883C2E8 is now accounted for to about 3.5% of the
  frame. Map fps (27.2 average, lowest 24.7) above every build before the swing rewrite (280-283: 25.4-26.7
  average, lowest 23.6-24.7), with 13 slots of measuring in the build.
- **0x0880EA20 by hand, now also** (vita/natives/d012_native_swing.hpp):
  - 0x0880D370's contact paths: a capsule reaching a node no longer hands the call back. With the parent
    outside the capsule, the tangent point (0x0880CEB4 with 0x0880CE88, 0x0880BEC0, 0x08868C14,
    0x089A47CC); with it inside, the projection (unless the node has no partner or bends less than the
    limit).
  - Nodes not yet initialized (the settling pass: placed at rest, or turned by at most +360 a frame toward
    it and aimed), and the first frame.
  - Still on the generated code (never seen in the [swing] counts): the paused frame, a local rotation to
    rebuild, stiffness (0x0880C430 takes its frame step from a register left over from the caller), the
    drift helpers.
  - Checked: 52 states identical in --abi mode (the two captures; angle limits; wind; capsules scaled
    1.5-40x; nodes placed inside capsules, with lengths shortened; nodes aimed at the centre; first frame;
    settling in each state, turning and not), and 0x0880CEB4 alone on 400 random machine states (both of
    its branches). Planted faults caught in each new path.
- **No VFPU register file kept** (d012_vfpu_local.hpp, D012_VF_SCOPE): a tracing build (D012_VF_TRACE)
  recorded, on all 52 states and 400 random calls of 0x0880CEB4, every lane a helper reads before writing
  it. None of the 128 lanes is ever read that way (only the condition register, in VCMP's merge), so
  nothing passes from one of the game's helpers to the next through the VFPU. Each helper now gets its own
  scratch file that the compiler keeps in registers; the 512-byte copy in and out and the stores of every
  intermediate are gone. The vectors the generated code stages in its stack frame (the parent's position,
  the parent-relative matrix, the root's inverse, the aimed matrix) stay in locals. D012_VF_EXACT keeps the
  old single file, for checking. The VFPU registers at 0x0880EA20's return are no longer the generated
  code's (nothing reads them: the [vf-trace] result above, and difftest's --abi).
  - Host instructions, one call, -O3: capture 1 (8 nodes) 2,911k generated, 1,038k in test 286, 772k now
    (-73% from the generated code); capture 2 (14 nodes) 4,666k, 1,711k, 1,268k (-73%). What is left is
    mostly the game's own arithmetic: the 4x4 products (19%), the saturation in its normalizations, the
    dot products, square roots and arc sines.
  - Checked again: 52 states and the 400 random calls identical.
- **Measuring cut back**: [pmu-fn] slots only on 0x0883C2E8, 0x0880EA20, 0x0886AB1C, 0x089B1994 and
  0x08B37604 (vita/pmu_functions.txt); the [objects] hook at 0x0883C2E8 taken out (its question is
  answered).
- A REGENERATION.
- **The test:** on the world map at the usual spot, "Hand-written: swing bones" on 15 s, off 15 s, on 15 s;
  then one battle with it on. Send the log. Kept if the game thread is lower in both on windows than in the
  off window, nothing looks different, and in battle the [swing] line shows the calls run whole by hand.

## Test 290 (overlay slots that measure)

Made on test 289.

- **Test 289's result** (log 12315ca0; world map 56-246 s): the overlay slots measured nothing. The
  user's overlay corpus has the brackets (units 0083, 0084, 0086), but the menu overlay is built as a
  module of its own (PortableKit.cmake, PORTABLEKIT_OVERLAY_MODULE_MIN_SIZE) that imports nothing, so the
  weak d012_pmu_begin/d012_pmu_end stay null there and the brackets do nothing. The main program's slots as
  in 287-288 (0x0883C2E8 48.7%; 0x0886AB1C 12.4%; 0x089B1994 8.9%; 0x0880EA20 8.6%; 0x0883AF80 3.1%;
  0x08831994 2.1%).
- **The fix**: the runtime passes the counters to the corpora. CorpusHostApi gains measure_begin and
  measure_end (corpus ABI 9; runtime.cpp forwards them to d012_pmu_begin/d012_pmu_end), CorpusRuntime
  gains measure_begin()/measure_end(), and apply_pmu_bracket.py's overlay brackets call those. Checked:
  the menu overlay generated here takes 5 slots, idempotent; the bracketed unit, runtime.cpp and difftest
  compile.
- **regenerate.sh** saves what it prints to vita/work/regenerate.log.
- A REGENERATION (the corpus ABI changed: everything is compiled again).
- **The test:** the world map at the usual spot (four enemies) for 30 s. Send the log.

## Test 289 (the world map's objects' methods, in the menu overlay)

Made on test 288.

- **Test 288's result** (log 7f1ffb28; world map 45-140 s): the [objects] line shows ten objects a frame
  in 0x0883C2E8. Four are of a class in the main program (methods 0x08831360, 0x0883D074, 0x08831698,
  0x088316A0, 0x08837CAC, 0x088316A8, 0x08833404). Six are of a class in the menu overlay: +24 0x08B37604,
  +48 0x08B2D3BC, +56 0x08B2D524, +64 0x08B37BCC, +232 0x08B2E864, +352 0x08B35118. The five new slots
  measured 0.1-0.2% of the frame each (0x0886E5D0, 0x08831DBC, 0x0882F664, 0x08833404, 0x088A98B4). The
  rest as in 287 (0x0883C2E8 49.9%; 0x0886AB1C 12.8%, 0x089B1994 9.4% inside it; 0x0880EA20 8.5%;
  0x0883AF80 3.1%; 0x08831994 2.0%). So the ~21% not yet accounted for is in the overlay class's methods
  (or 0x0883C2E8's own body).
- **[pmu-fn] slots on overlay functions**: apply_pmu_bracket.py now also runs on each overlay's corpus
  (regenerate.sh, --overlay). An overlay's unit holds many functions, so its entry is bracketed only for
  the listed addresses, known by the entry id the runtime passes or by ctx.pc; a function it can't find is
  reported and skipped. Checked on the menu overlay generated here from OVL_MENU_APP.ELF: 5 slots placed
  (0x08B35118 is not a function in that corpus), idempotent, the unit compiles with the VitaSDK at -O3.
  The overlay methods take the slots of eight measured at 0.7% or less (vita/pmu_functions.txt; 13 of 16).
- A REGENERATION.
- **The test:** the world map at the usual spot (four enemies) for 30 s. Send the log.

## Test 288 (where the rest of 0x0883C2E8's time goes)

Made on test 287.

- **Test 287's result** (log a7c51187; world map 46-143 s): 0x0883C2E8 49.0% of the frame with its callees
  (14.7% stalled on data). Measured inside it: 0x0886AB1C 12.7% (18.6% stalled; 0x089B1994's 9.3% is inside
  it, 22.3% stalled), 0x0880EA20 8.4%, 0x0883AF80 3.1%, 0x08831994 2.0%, 0x08831360 0.7%, 0x0883D074 0.5%,
  0x0882F784 0.2%. About 21% of the frame unaccounted for. 0x08827AC0, 0x08851078, 0x08815330, 0x0880496C
  and 0x08828248 never ran on the map. Battle: 0x0880EA20 0.59 of about 2 calls a frame whole by hand; 0.82
  handed back (capsule contact), 0.61 not covered (a node not initialized).
- **The [objects] line** (vita/natives/d012_object_tally.hpp, a hook at 0x0883C2E8's entry that only counts):
  the 24 functions 0x0883C2E8's objects have most often at the eight method-table offsets it calls through
  (+24, +40, +48, +56, +64, +176, +232, +352), a frame. Their tables are not all in the main program, so
  they can't be read from it.
- **[pmu-fn] slots**: the five that never ran on the map swapped for 0x0886E5D0, 0x08831DBC, 0x0882F664,
  0x088A98B4, 0x08833404 (direct callees and the main tables' +176 function).
- A REGENERATION (vita/natives and pmu_functions.txt changed).
- **The test:** the world map at the usual spot (four enemies) for 30 s. Send the log.

## Test 287 (0x0883C2E8 split by subtree; why swing calls aren't covered)

Made on test 286.

- **Test 286's result** (log b9ad55a4; world map, same spot, on 70-156 s, off 180-201 s, on 218-305 s): kept.
  - 0x0880EA20 a call: 255k / 414k / 254k cycles, 107k / 231k / 107k instructions; 8.6% / 13.2% / 8.8% of
    the frame. Core 0: 14.91 / 15.49 / 14.45 M cycles a frame; game thread 35.10 / 36.88 / 33.78 ms; fps
    27.9 / 27.0 / 28.8. The rule (1 ms lower in both on windows) met: 1.8 and 3.1 ms. Picture right.
  - Coverage: on the map 4.95 of 5 calls a frame whole by hand, 0.05 handed back. In battle 0.39 whole,
    0.74 not covered, 0.56 handed back a frame (0x0880EA20 is 2.5-3.5% of the frame there).
- **0x0883C2E8 split by subtree** (the standing rule): eleven more [pmu-fn] slots (16 of 16), on its largest
  callees, direct and through the object's method table at +1348 (six tables in the main program; each
  object's calls at table offsets 24, 40, 48, 56, 64, 176, 232, 352): 0x0883D074, 0x08827AC0, 0x0883AF80,
  0x08851078, 0x08831360, 0x08831994, 0x08815330, 0x0880496C, 0x08828248, 0x0886AB1C, 0x0882F784
  (vita/pmu_functions.txt). 0x0880EA20 is one of its callees (through 0x088281E0). Each slot costs about
  2,000-2,500 cycles a call, so this build's frame times run a little higher than 286's.
- **The [swing] line** gives the reasons: not covered (paused, first frame, a node not initialized, a local
  rotation to rebuild, stiffness, drift helper, other) and handed back (capsule contact, fmodf). Checked
  again on the 16 states: identical.
- A REGENERATION (vita/natives and pmu_functions.txt changed; ccache keeps it short).
- **The test:** the world map at the usual spot (four enemies) for 30 s, then one battle (any). Send the log.

## Test 286 (0x0880EA20, swing bones, by hand)

Made on test 285.

- **0x0880EA20 by hand** (vita/natives/d012_native_swing.hpp; "Hand-written: swing bones", Settings,
  Developer, on, back on at every start). The whole subtree in plain C++ with no runtime calls inside:
  the frame loop, the bone lookups, 0x0880C31C, 0x0880C5A4, 0x0880D370 (with 0x0880BF5C), 0x0880C838 (with
  0x0886808C, 0x0880C150 and fmodf), 0x0880CAB4, 0x08867FEC and the vector helpers, the VFPU work on a local
  copy of its registers (the library's exact operations).
- Covered: a running frame (step above 0) after the first, every node initialized, no local rotation to
  rebuild, no stiffness, no drift helper. Wind included: the gust slots (C+56) and their draws from the
  game's rand (0x09AF8B00) when the wind strength (C+12) is above 0. Anything else runs the generated
  code. Where a capsule reaches a node, or fmodf would see a value that is not finite, the call puts back
  everything it wrote and the generated code runs the call.
- Checked with difftest --state --abi on test 285's two captures and six variants of them (every node's
  angle limits narrowed, across the +-pi seam, at random: the clamping and fmodf run) and eight more with wind
  (strength above 0; slots whose time has run out, running, of length 0; two rand seeds): identical (calls,
  ABI registers, every RAM byte above the stack). Planted faults are caught: one velocity 1 ulp off, rand's
  increment off by one.
- Host instructions for one call (callgrind, the subtree's units at -O3): capture 1 (8 nodes) 2,911k
  generated, 1,038k by hand (-64%); capture 2 (14 nodes) 4,666k, 1,711k (-63%). The subtree was about 13% of
  the game thread on the world map (test 284's [pmu-fn]).
- **The [swing] line** (every PMU window): the switch, and 0x0880EA20's calls a frame run whole by hand, not
  covered, and handed back.
- The capture hook is off (D012_CAPTURE_SWING turns it back on).
- A REGENERATION (vita/natives changed; ccache keeps it short).
- **The test:** on the world map at the usual spot (four enemies), "Hand-written: swing bones" on 15 s, off
  15 s, on 15 s. No replay. Send the log. Kept if the game thread is at least 1 ms a frame lower in both on
  windows than in the off window, and the picture is right (capes, hair and cloth move as before). The
  [swing] line shows how many calls were covered.

## Test 285 (captured states for the 0x0880EA20 rewrite)

Made on test 284.

- **Test 284's result** (log 205853aa): the switch works, and the game's code reads the menu's switch.
  - The bypass covers 16 bone blocks and 10 world blocks a frame on the world map. The other 269 bone blocks
    a frame go to sub-lists (12 BONE words and a RET, called), which it can't reach.
  - The list reader reads about 280 blocks a frame even with the switch off: blocks written while it was on,
    in lists the game keeps and runs again (the game reuses its display lists across frames).
  - On and off look the same on the map: frame 37-42 ms either way, list reader 28.6-34.0 on, 29.3-30.6 off.
  - Dropped from the plan (the reviewer's rule: one or two milliseconds at most). It stays in, on; no more work
    on it.
- **Captured states** (vita/natives/d012_capture.hpp, PortableKit/host/kernel/stall_watchdog.cpp): the 3,000th
  and 3,001st calls of 0x0880EA20 write the whole machine state at entry (registers, VFPU, guest RAM) to
  ux0:data/D012/state_0880EA20_1.bin and _2.bin. The game stops for the few seconds the files take; this build
  is for capturing, not for measuring.
- **difftest --state FILE** (PortableKit/tools/difftest): runs the captured function from that state in two
  builds (the generated code, and the one with the rewrite) and compares every call, register and RAM byte:
  the bit-exact check plan.md asks for, on real data rather than made-up states (which don't get far into
  0x0880EA20: its inputs are a character's chain of bone records).
- apply_hot_natives.py: a hand-written function can now be hooked behind the [pmu-fn] wrapper
  (apply_pmu_bracket.py renames the body recomp_unit_N_measured).
- A REGENERATION (vita/natives changed; ccache keeps it short).
- **The test:** the world map for about a minute (the captures come about 25 s in: a pause of a few
  seconds). Send ux0:data/D012/state_0880EA20_1.bin and state_0880EA20_2.bin (zipped: about 2 x 64 MB,
  mostly zeros), and the log.

## Test 284 (why test 283's switch did not turn the bypass off)

Made on test 283. Nothing changes in what the game or the reader do; this build adds counts.

- **Test 283's result** (log dd1edbfd): the switch didn't work as an on/off. With "Bypass: model matrices"
  off, the list reader still read about 88% as many matrix blocks as with it on. For example, in battle
  about 215 blocks a frame off against 245-250 on; on the results screen 220 off against 236 on. Only the
  difference (about 30 a frame in battle) went back to commands. So none of the three replays ran without
  the bypass, and test 283's on/off/on doesn't measure it. For the record, every replay ran at 28.27 fps,
  with the list reader at 30.1, 29.6 and 29.9 ms; the rule (1 ms lower with it on) wasn't met either way.
- What the code says: both calls read the switch on every block (checked in the VitaSDK's code for unit
  0107), and no other code writes the marker. So the blocks read with the switch off are either copies of
  words written while it was on (the game reusing its own list words), or the generated code reading a
  different switch from the menu's.
- **The [bypass] line** (every PMU window, next to [split]) settles which:
  - the switch's state;
  - per frame, bone blocks written as floats, left as commands because the switch is off, left as
    commands for an address or number, and in sub-lists (the drawer's other mode, never bypassed); world
    blocks the same way;
  - whether the switch the game's code reads is the menu's (both addresses printed).
  If the game's code writes no blocks with the switch off while the reader still reads them, the game
  copies list words it wrote before (the reviewer's check 3: it reuses its lists).
- The splice now hands the bone loop's mode to the call (to count the sub-list bones); the call declines
  it as before. The test adds that mode: 200,000 cases, 0 differ; 15 of 15 planted faults caught.
- A REGENERATION (vita/natives changed; ccache keeps it short).
- **The test:** on the world map, the switch on for 15 s, then off for 15 s (Settings, Developer). No replay.
  Send the log.

## Test 283 (the model-matrix bypass; the settings page cleaned up)

Made on test 282.

- **"Bypass: model matrices"** (plan.md's main project; Developer page, on, back on at every start). The game's
  model drawer (0x089B2DE8) writes each bone matrix as a BOFS word and 12 BONE words, and each world matrix as a
  WORLDN word and 12 WORLD words, each data word the command and the float's top 24 bits (lwr from the float's
  address + 1). With the switch on, the same 13 words hold a port marker (a NOP with tag 0xA6, the kind and the
  number command's value) and the 12 floats, already truncated to 24 bits; the list reader takes them into
  its matrix in one step instead of 13 trips through its loop. Same size and place, so the list pointer, the
  room checks and every address the game keeps into the list are unchanged; the registers the game's code
  leaves (t2-t4) are made as before.
  - Game side (vita/natives/d012_matrix_bypass.hpp; vita/apply_hot_natives.py): the two blocks inside the
    generated 0x089B2DE8 (the bone loop at 0x089B3E80, the world matrix at 0x089B3D04) are wrapped in a call
    that writes the floats and returns true, or writes nothing and returns false (switch off, an address not
    4-aligned, a number over 0x7FFF), when the generated statements run as before. A hand-written function
    can take over only at a function's start, and these blocks are inside a 1,312-instruction function, so
    the splice works on the generated text; it must match exactly what the generator writes for those
    instructions, or the build stops.
  - Not covered: bone matrices of models drawn through sub-lists (bit 17 of the submesh's +40: 12 BONE words
    and a RET, reached by CALL). Their blocks have no number word to hold a marker, so they stay commands.
  - List reader (PortableKit/host/gpu/ge_state.cpp, GeState::kMatrixTag): the marker and the 12 floats do
    exactly what the 13 commands do: the number command through handle_command, then each word as the BONE
    or WORLD case does it, with the data word the game would have written. That includes the registers, the
    write index, the state versions (by change and on every write), and ending a pending merged draw before a
    bone block (as BOFS did; a world block does not, as WORLDN did not). If the stall address falls inside a
    block, the reader stops at the marker and reads the block again later. The compiler shadow records the
    commands the floats stand for.
  - The [reader] line adds the matrix data a frame: words read as BONE/WORLD commands, and blocks read as
    floats. These show how much the bypass covers.
- **Checked** (vita/natives/tests/matrix_bypass_test.cpp, matrix_bypass_test.sh):
  - Game side: 200,000 random cases (matrices of any bits: NaN, infinities, denormals, -0; aligned and
    unaligned addresses; numbers that fit and that do not; switch on and off) against the generated
    statements. Results: t2-t4 identical; the marker and the truncated floats exactly where the commands
    were; nothing else written; declined exactly when it must.
  - Reader side: 12 seeds of random lists (1,500 items each; called sub-lists with merged strips, skinned
    draws with 1-8 weights, bone and world matrices, three-quarters of them as blocks; the drawer's
    sub-list bones; port markers). Each run in 16 configurations: versions by change or on every write,
    every draw's state filled or not, merging on or off, read in one go or in pieces with the stall
    anywhere. 192 runs, 162,292 draws: every draw identical (its state byte for byte, bone matrices,
    versions, vertices, indices), with the same merging.
  - Planted faults: 14 of 14 caught (8 in the reader, 6 on the game side).
  - PortableKit's ge_version, compiler_shadow and merge_draws tests pass.
  - VitaSDK -O3: unit 0107 with the splice, ge_state.cpp, gxm_renderer.cpp and d012_camera.cpp compile
    with no new warnings.
- **What it can gain** (said before building it, from earlier logs): test 273 read all matrix words in one
  loop and took 3.6-4.7% (about 1-1.4 ms a frame) off the list reader on the map. The game thread's share
  is at most the encoding work in 0x089B2DE8 (1.7-1.9 ms a frame for the whole function, everything it
  calls included), and the bypass doesn't remove that work: it stores truncated floats instead of command
  words, at about the same cost. The frame is held by the game thread (34-39 ms), not the reader (29-31 ms).
- **What the game could see**: the words inside those blocks in its own list memory. Nothing found reads
  them back, but that isn't proven. The replay check below covers it: a replay that reads list memory
  back and gets floats instead of commands would come out different.
- **Settings page cleaned up**: taken off the Developer page, their settings kept: "Hand-written:
  animation" (on since 279), "Second core: animation" (off: slower in tests 280 and 281), "Hand-written:
  model drawer" (off: test 279's rule failed). Their lines go from vita_settings.ini at the next start.
- A REGENERATION (vita/natives and apply_hot_natives.py changed; ccache keeps it short).
- **The test** (rule fixed before): Replay 17 three times, from the start to the results screen, with
  "Bypass: model matrices" on, off, on (set it in the menu before each replay starts). For each replay, the
  mean of the [cores] windows from the first full battle window to the window before the end spike, as in
  this test's comparison of 280-282. Keep it if the list reader's ms a frame is at least 1 ms lower with it
  on than off in both pairs and the game thread's ms is not higher by more than 0.3 ms. Every replay must
  end the same way, and the picture must be right (characters posed and placed as with it off).

## Test 282 (plan.md: the quick fixes)

Made on test 281. Follows plan.md's "Quick fixes", in its order.

1. **"Second core: animation" off**: the frame was slower with it in test 281. Its default is off and it is
   no longer saved in vita_settings.ini (a saved "on" from 281 would have kept it on): it starts off every
   time.
2. **guest-store-alias.patch: tried, not taken.** Applied as given, it changes what the generated code
   computes. The difftest (PortableKit/tools/difftest), the eight hottest units including the model module
   (0107-0110, 0024, 0046, 0053, 0091), built at -O3 before and after the patch, 717 functions, 16 trials
   each, --no-chain: 0x089B2974 differs (RAM written differently), deterministically (each build against
   itself: 0 differ). Narrowed down:
   - with -fno-strict-aliasing the patched build matches the original (so it is the aliasing the patch
     gives the compiler, as intended, reaching something it should not);
   - the patch's write_lef alone: 0 differ; its write_le16/write_le32 alone: differs;
   - not the float loads (read_lef as a 32-bit integer load plus bit_cast: still differs) and not the
     unaligned typedef (the plain union instead: still differs);
   - not only accesses the PSP cannot make: with every random word the difftest makes 4-byte aligned (a
     copy of the difftest), 0x089B2974 still differs (trial 5 of 2,000).
   The exact store and load that change order are not found yet. Since replays depend on bit-exact results
   (plan.md's rule for rewrites), the patch is not in this build; it is kept in vita/experiments/.
3. **D012_OVERLAY_HOST_ADDRESSING on** (vita/regenerate.sh: default 1; 0 turns it off): the overlays now
   use host addressing as the main executable has since test 106 (about 1.5 ms saved there). Not checked
   with the difftest here: the overlays' generated code (vita/work) is not in this workspace.
4. **[hot] line longer**: the log kept at most 400 characters of a line, which cut each [hot] line partway
   through its 32 entries (and its "and N more, X% together" end); now 4,096 characters, and the top 96.

## Test 281 (the animation's worker: chunks, awake through the update)

Made on test 280.

- **What 280 showed** (its log, Replay 17): with "Second core: animation" on, 0x089B1994 took 89,000-95,000
  cycles a call on the game's core ([pmu-fn]), off 80,000-80,500: about 12% slower, the rule failed. The
  [split] line: 10.4 of 16.5 calls a frame shared (the rest had a channel that calls out; no call held back by
  type 3), about 54 groups a call, the worker taking 19% of them. Costs on the game's core: two atomic
  operations a group on lines both cores write (about 108 a call), a pre-pass over the channels and the
  context's copy (instructions a call 44,000 to 47,000), and a worker mostly asleep: the update's calls come
  further apart than its 400 us of spinning, so each call woke it again.
- **Changes** (d012_split.hpp): groups taken in chunks (an eighth of a call's groups at a time, 2 for fewer
  than 16): about 16 atomic operations a call instead of 108; no count of finished groups (the wait for the
  worker to leave already covers it: test 280's planted fault showed it); the worker's count added once a job;
  the fields each thread writes on their own cache lines; the worker spins 4 ms after a job instead of 400 us,
  so it stays awake through the update (it is below audio and file I/O on core 3, which preempt it).
- **Checked**: mode 13 again, seeds 1-4, both evaluation paths, 7,000 cases, 4,800 shared, about 30,000
  groups by the worker: 0 differ; ThreadSanitizer 600 cases, about 3,100 worker groups, no report. On the
  PC a 56-channel call by hand takes 2-3 us, too short for a second core to pay (4.8-7.6 us split): only the
  Vita's 200 us calls can show whether it does.
- **The test** (the rule fixed before): Replay 17, "Second core: animation" on, off, on, each for at least two
  [pmu-fn] lines in the same stretch: keep it if 0x089B1994's cycles a call with it on are below the "off"
  window's both times. The [split] line's worker share says how much of the work moved.

## Test 280 (the animation's channels on two cores)

Made on test 279.

- **"Second core: animation"** (new, Engine settings, under "Hand-written functions", on): a call of
  0x089B1994 shares its channels with a worker thread on core 3 and returns when both are done
  (d012_split.hpp; vita/natives/PLAN_CORES.md says why inside the call: the game reads the pose right after
  0x0886AB1C, so the work cannot run on past the call). The channels are grouped by bone (in blend modes
  other than 0 a channel updates its bone's slots, so a bone's channels stay in order on one thread); each
  group is taken by whichever thread reaches it first, so with the worker asleep or busy the game thread does
  them all. A call is shared only when it has at least 8 channels and 2 bones, none of its channels can call
  0x089B9150 (a call there can stop short and hand the loop to the generated code), and all are of
  interpolation types 0, 1, 2 or 4: type 3 and the types above 4 read what the channel before them left
  (found here: their results change with the order), so a call with one runs in order as before.
  The worker: core 3 (the user core 2 where refused), priority 0x70 (below audio and file I/O on that core),
  spins 400 us after a job for the next (they come in bursts in the update), then sleeps; the game thread's
  FPSCR with each job. Results in memory are the sequential run's; the scratch the calling convention does
  not keep (VFPU registers, hi:lo, the FPU condition) holds the game thread's last channel.
- **[split] line** (every 5 s, next to [anim]): calls shared a frame, their groups, groups the worker took,
  and calls run in order by reason (a channel could call out; a channel's type; too small).
- **Checked** (tests/model_test.cpp mode 13: the whole of 0x089B1994, generated against native with the worker
  on its own thread, spinning so it takes groups): seeds 1-3, both evaluation paths (the hand-written and the
  generated statements), 6,000 cases, 4,800 shared, about 29,000 groups taken by the worker: 0 differ (memory,
  v0, v1, the s and f20-f31 registers, the calls). ThreadSanitizer: 450 cases, 2,300 worker groups, no
  report. Planted faults: 5 of 6 caught (the other, not waiting for the last group, gives the same result:
  the wait for the worker to leave covers it).
- **"Hand-written: model drawer" off by default**: test 279's rule failed (Replay 17, 0x089B2974 1.17 /
  1.13 / 1.28 ms with it on, off, on). The code stays (its reads and writes are known, for the plan).
- **The test**: Replay 17, CPU profiles with "Second core: animation" on, off, on, the same stretch each
  time: keep it if 0x089B1994's own time and the frame are lower in both "on" windows. The [split] line says
  how many calls were shared; animations must look as with it off.

## Test 279 (the model module by hand, batch 1: the animation path)

Made on test 278.

- **d012_native_model.hpp** (new), "Hand-written: animation" (Engine settings, under "Hand-written
  functions", on): 0x089B296C (0x089B263C with flags 0xFFF), 0x089B263C (an object's attachments and
  motions: the chosen motion alone, or the blend: the fade, the weights toward the chosen one, each motion by
  its share of the running sum, the rest to record[count]), 0x089BD534 (an attachment's clip time and the
  frame in its channels' run tables), 0x089BD344 (a channel's value into the attachment, by the jump table
  at 0x089D26A8), 0x089B9150 (0x089B1994's other channels: 0x089B86C4, then 0x089B83AC or 0x089B81B4) and
  0x089B86C4 (such a channel's keys into a block of four-component groups: the key search from the cursor,
  the time wrapped by the format's modes (0x089B7DF0), then by type the key's values, lerp, Bezier, slerp, or
  per component the cubic in time (0x089B7F8C) and its Bernstein weights).
  Also 0x089B83AC (a value into a bone by kind: the lerp, slerp and Euler angles by the table at 0x089D21AC, and
  kinds 66, 67, 71) and 0x089B81B4 (a value into a material color, kinds 130-136 and 152).
  Calls between them go straight to the hand-written functions (the hooks); v0, hi:lo, the VFPU registers, the
  stack frame and the callee-saved registers as the generated code leaves them.
- **Checked** (tests/model_test.cpp, model_test.sh): each against its generated function, the callees a stub of
  the test's own that logs every call (target, a0-a3, f12, f13, sp, ra) and changes the fields read again
  after a call. 0x089B263C, 0x089BD534, 0x089BD344, 0x089B9150: 20,000 random cases a seed, seeds 1-3, 0 differ.
  0x089B86C4: 110,000 cases (seeds 1-4; half and float keys, types 0-5, the wrap modes, 0-8 keys, 0-12
  components, NaN and infinite values, any cursor), 0 differ, memory, v0, hi:lo, the 128 VFPU lanes and the
  prefixes compared; 0x089B7F8C and 0x089B7DF0 alone 300,000 cases each, 0 differ. Planted faults: 0x089B263C
  7 of 8 caught (the eighth gives the same result), 0x089BD534 7 of 9 (the other two give the same result: a
  16-bit store), 0x089BD344 6 of 6, 0x089B9150 3 of 3, 0x089B86C4 and its helpers 16 of 19 (two of
  them by the native never returning: the test hangs; the other three give the same result). VitaSDK -O3 compile of the units holding
  them, hooks applied, and of d012_camera.cpp. 0x089B83AC: 80,000 cases, 0 differ, 10 of 10 faults caught;
  0x089B81B4: 80,000 cases, 0 differ, 11 of 11 faults caught.
- **What the map's profile says** (test 278): 0x089B296C 2.39 ms a frame with what it calls, 0x089B1994 2.36
  of it on its own; the functions above take the other 0.03 ms. So this test changes no frame time measurably:
  it is the animation path written by hand around 0x089B1994 (which tests 274-277 wrote), and the check is
  that animations stay right.
- **"Hand-written: model drawer"** (new, Engine settings, under "Hand-written functions", on): 0x089B2974 (the
  skeleton's bone matrices: the root quaternion's rotation, then per bone the parent's matrix, scale,
  translation, the rotation rows from the quaternion and vmmul; 0.43-0.51 ms a frame on its own in Replay 17)
  and 0x089B2CCC (whether a bone is another's ancestor, up the parent chain; 0.31-0.57 ms).
  0x089B2974 runs the library's own VFPU operations (so the same rounding) on a local copy of the VFPU
  registers: the generated code works on ctx.vfpu, which the compiler must assume every guest store can
  change, so it loads lanes again after each store. In the Vita build the native is 1,124 instructions with
  331 loads and 315 stores, the generated function 1,733 with 487 and 512. On the PC test machine the two take
  the same time (0.43 us a 12-bone call), where the extra loads cost little; the Vita's core is in order, so
  measure. 0x089B2CCC reads the bones' base once (the generated code reads it, and its saved ra, each step);
  its time is the chain of dependent loads, which stays.
  Checked: 0x089B2974 110,000 random skeletons (0-12 bones, parents and roots, the given-matrix, scale and
  identity flags, NaN and infinite values), 0 differ, memory, v0 and the 128 VFPU lanes compared; 0x089B2CCC
  90,000 cases, 0 differ. Planted faults: 0x089B2974 13 of 14 caught (the other, not copying the prefixes
  back, gives the same result: they end at their defaults), 0x089B2CCC 4 of 4 (one by never returning).
- **Batch 2 (the model drawer, 0x089B46F8 > 0x089B4480 > 0x089B2DE8) is not in this test.** 0x089B2DE8 is
  about 1,100 instructions of GE command building with the VFPU matrix helpers 0x089BA200-0x089BA430 inlined;
  the only gain a rewrite can give is the same local-VFPU change as 0x089B2974's. This test measures whether
  that change gains anything on the Vita: if 0x089B2974 gets faster with the switch on, 0x089B2DE8's matrix
  work gets the same treatment next; if not, neither will.
- **The test**: Replay 17 profiles on, off, on ("Hand-written: model drawer"): 0x089B2974 and 0x089B2CCC's
  own time a frame, and the frame. Keep the switch if both are lower with it on in both "on" windows.

## Test 278 (depth ties for overlays only)

Made on test 277.

- **The user** (test 277): in the labyrinth, "Depth ties" off fixed the ground at the foot of the scenery. In
  Replay 20 the EX Burst background moves with it on and off; the ground flickers with it off and for one frame
  with it on. The replay deviation did not come back (map, battle, Replay 17). Test 277's CPU profiles of
  Replay 17 compare different parts of one replay (off 1080-1185 s, on 1257-1327 s): 35.7 / 38.7 / 36.3
  against 36.1 / 39.2 ms a frame; not a pair. The moves cost the GPU nothing.
- So the moves are needed for layers in one plane (Replay 20's ground) and wrong for depth-writing scenery
  drawn later (the labyrinth's rocks, moved 13/64 of a step against 5-12/64 for the ground over their bases).
- **gxm_renderer.cpp, "Overlays only"** (Developer page under "Depth ties", on, back on at every start): only
  draws that do not write depth are moved (by the depth-writing draws counted before them, as before); a
  depth-writing draw keeps its own depth and is still counted. Off: every draw moved, as in tests 249-277.
  The draw log's "moved N/64" is now the draw's own move.
- **The rule (fixed before the test)**: the labyrinth's ground at the foot of the scenery whole and Replay 20's
  ground as with test 277's "Depth ties" on, the EX Burst background moving. Kept (on by default) if so;
  otherwise the draw logs of both say which layers need what.

## Test 277 (no held draws in menus; 0x089B1994's last channels by hand; a "Depth ties" switch)

Made on test 276.

- **Test 276's log** (map, a labyrinth fight, a custom battle, Replay 17): character select reached from the
  title held nothing (0% of frames; up to 956 2D draws a frame drawn at once, the drawing thread 3-16 ms a
  frame). Reached after a battle it held every frame: the battle's HUD had left holding on, and character
  select kept it on, its draws losing their depth writes to a later clear (1,175 a frame); the drawing thread
  56 ms a frame (test 275: 140-176 ms; test 276's decisions took the search out, the copies of the held draws
  stayed). Over the rule's 33 ms.
- **Holding tied to the battle overlay**: overlays.cpp tells a hook each time it installs an overlay
  (`set_overlay_installed_hook`); d012_camera.cpp's hook allows holding (gxm::set_hold_allowed) only while the
  installed overlay is "battle" (fights and the world map), not "menu". And a frame holds only after a frame
  with a 3D draw (`g_frame_3d`). In fights nothing changes.
- **0x089B1994 by hand for every channel** (d012_native_089B1994.hpp, `evaluate_rare`, called from
  `evaluate_native` for what part 2c left to the generated statements; on the map 16-35 channels a frame):
  - float keys: the key search on float times (stride 4n + 4), in caller-saved registers, the s registers kept;
  - type 2, cubic keys (half and float): per component a value, an in and an out tangent; a Bezier through
    key, key + out, next + in, next (control points scaled by the T prefix's 3, the weights through quad 1's
    swizzles 0x14/0xEE, vtfm4 of M_36);
  - type 3 (five words a component): the search with its stride, C000 kept;
  - kinds 73/74, Euler angles: the half angles' cosines and sines, their products, q6 + q7 with the lanes of
    q7 the order negates; then as kind 75;
  - kind 75 weighted: the slerp from the bone's quaternion to the value by the weight (the key slerp's code).
  The common channels keep test 274's code (single key 227, slerp 765, lerp 430 instructions a call on the PC,
  as before). Only a VFPU prefix pending at the start still declines to the statements; the [anim] line's
  "declined" counts those (expected 0).
- **Checked** (tests/native_eval_test.cpp, now with types 2 and 3 laid out as their strides, and two NaNs counted
  the same): seeds 1-4, 30,000 cases each, 0 differ from the generated statements in memory, the 128 VFPU
  registers, the VFPU control, hi, lo and the s registers; per seed about 3,800 float-key, 3,500 half cubic,
  500 float cubic, 4,100 type 3, 5,500 Euler and 6,000 weighted-quaternion cases. Five planted faults caught
  (2,510-3,928 differ each). VitaSDK -O3 compile of the unit holding it.

- **"Depth ties"** (Developer page, on, back on at every start; gxm::set_depth_ties): off, no screen draw is
  moved. Test 276's draw log at 434.7 s: the dark bases of the rocks show through the ground in one frame and
  not in the next, with the same draws and the same moves in both (the ground's layers 5-12/64 of a PSP step,
  the rocks of the later scene 13/64). The switch shows whether the moves are the cause.
- **The rule (fixed before the test)**: character select after a battle at 30 fps with the drawing thread under
  33 ms a frame; a fresh start straight into Replay 17 plays as before; on the map the [anim] line says
  declined 0. Kept if so. "Depth ties": the user's look at the labyrinth ground with it off and on.

## Test 276 (character select's held draws decided without the square; test 275's animation change out)

Made on test 275.

- **Character select at 10 fps** (test 275's log after a labyrinth fight, 569-620 s): the game 0 ms a frame,
  the GPU 10 ms, the drawing thread busy 140-176 ms a frame with 9-10 ms of it in draws. That screen holds
  1,172-1,175 2D draws a frame (`HUD (2D draws held ...)`), every one losing its depth write to a depth clear
  at the end, so test 258's search (flush_held) went through every later held draw for each one: about 690,000
  steps a frame over a 1 MiB array. The drawing thread's time grew with the square of the held draws: 341 held,
  30 ms; 629, 96 ms; 986, 140 ms; 1,172, 175 ms.
- **held_depth.hpp** (new): the decision as a function of each held draw's key (its rectangles, depths and
  kind). `decide()` asks, per run of draws between two depth clears, whether any draw could stop the search
  (the least depth of those testing greater-or-equal and greater, and whether any tests otherwise); only
  when one could does it search draw by draw (`dead_exact()`, test 258's loop). flush_held builds the keys and
  takes its decisions from it. Same decisions: tests/held_depth_test.cpp, 3 seeds of 20,000 random runs
  (5.2 million decisions, a third of them losing the depth write), 0 differ from test 258's loop (copied into
  the test) or from `dead_exact()`; four planted faults caught (87, 8,181, 1,467 and 1,313 differ).
  Character select's shape on the PC: 4.8-5.5 us a frame against 1.54-1.59 ms for test 258's loop.
- **The draw log** (gxm_renderer.cpp, emit_draw): each 3D screen draw (every screen draw in a tap's log) gets a
  line "effect draw depth: moved N/64 of a PSP step ..." with its depth function, depth write, scene and
  vertex count. Test 275's labyrinth draw log, frame 14: the nearest strip of ground is missing from the first
  screen scene on (draw_log_14_pass_1 to _4), with dark 8-pixel blocks along triangle edges; frames 13 and 15
  are whole. The three frames draw the same textures in the same order (frame 14 has two more depth-writing
  ground draws in the first scene: 14 against 12 and 17), so the difference is in how the renderer drew
  them; the move each got is the first thing the next log shows.
- **Test 275's animation change taken out** (it failed its rule). The world map, the setting on, off, on:
  0x089B1994's own 4.79, 3.88, 3.88 ms a frame; the rule wanted it 5% lower with it on in both pairs. Gone: the
  inline half conversion, the key prefetch, the "Animation: fast halves and key prefetch" setting, bit 4 of
  `d012_fast_mask`, tests/half_test.cpp. d012_native_089B1994.hpp, native_eval_test.cpp, pmu.cpp and
  d012_camera.cpp are test 274's again; tests/anim_bench.cpp stays.
- **Replay 17**: started fresh and played straight away, it plays as before (test 275's log1, the animation
  change on). It changed once after the map and a labyrinth fight (log2); not again with either setting off,
  nor after. The GRAPHICS heap (7.5 MiB) runs out in every Replay 17, and how far depends on what came before:
  in log2 a 368,504-byte block found 357 KiB at most and came from the extra memory. Not tied to any change.
  The replay check is a fresh start straight into Replay 17.
- **The rule (fixed before the test)**: character select after a labyrinth fight, the `rendering on its own
  core` line: busy under 33 ms a frame with over 1,000 held draws, and the same picture. Kept if so.

## Test 275 (0x089B1994: fast half conversion and the next channel's keys prefetched)

Made on test 274 (no stop in its first Replay 17; no program logged as slow).

- **Why**: on the world map 0x089B1994 is the largest single function, 4.1-4.2 ms a frame of its own time,
  ~1,100 channels a frame, all evaluated by hand since test 270. The PMU puts it at IPC 0.62 with 29% of its
  cycles stalled on the data cache; on the PC, each half went through a call (`vfpu_expand_half_bits`).
- **d012_native_089B1994.hpp**, behind bit 4 of `d012_fast_mask` (Engine settings "Animation: fast halves and
  key prefetch", on by default):
  - a half with a normal exponent converts inline by shift and add (the zero, subnormal, infinity and NaN
    cases still go through `vfpu_expand_half_bits`);
  - while channel N is evaluated, the first 64 bytes of channel N+1's keys are prefetched, as the bone
    already was.
- **Checked on the PC**: all 65,536 halves (with high bits set) give the same bits as `vfpu_expand_half_bits`
  (tests/half_test.cpp); tests/native_eval_test.cpp, seeds 1-3, 30,000 cases each, half of them on the new
  path: 0 differ against the statements; faults 1-3 caught. Instructions a call (tests/anim_bench.cpp,
  callgrind): single key 234 -> 222, slerp 802 -> 768, lerp 458 -> 431 (3-6% fewer). The prefetch only shows
  on the Vita.
- **pmu.cpp**: `d012_fast_mask` is 16 | 8 | 4; the [anim] line names the new state.
- **The Settings menu cleaned up** (rows no longer used; their ways kept as they were by default):
  - Developer page: "2D shapes in the game's colour" (on since test 244) and "Jump tables called directly"
    (on since test 202) taken out, with the "Mark map", "Mark gateway" and "Mark battle" log marks (test 66's
    comparison; vita/perf/compare_test66.py, which read them, deleted).
  - Developer page measurements: "Test world map drawing" and "Test renderer changes" taken out (last used
    around tests 92-120). "Record CPU profile" and "Record GPU profile" stay.
  - A saved value of a removed row is dropped from vita_settings.ini at the next start, as before.
- **The rule (fixed before the test)**: on the world map, the setting on/off/on in 30-second CPU profile
  windows. Kept if 0x089B1994's own ms a frame is at least 5% lower with it on in both pairs; otherwise taken
  out.

## Test 274 (shader programs read at the start; slow ones logged)

Made on test 273 (its matrix runs taken out: see below).

- **Why**: test 273's first Replay 17 stopped for 1.48 s (1853.4 s: "every thread waiting", the game in host
  code waiting on the renderer, audio running dry) while the drawing thread spent 26.8% of that stretch on
  "its programs" (about 5% normally). The later replays did not stop. There is no ux0:data/D012/shaders folder,
  so nothing was compiled: every program came with the build, read from app0:shaders the first time each was
  used in the session, on the drawing thread, while the replay streamed from the same memory card. (The
  likeliest cause, not proven: the renderer did not time it.)
- **gxm_renderer.cpp**: every program file (the cache folder, then app0:shaders: 98 files, 396 KiB) read once
  when the renderer starts ("N program files read at the start" in the log); during play a program costs no
  file read. A program first used during play that takes over 20 ms to make ready (its file, a compile, or the
  shader patcher's fragment or vertex program) is logged with its name and time; a compile during play is
  logged too.
- **Test 273's matrix runs taken out** (they failed its rule). On the world map, runs on/off/on in 30-second
  profile windows: the list reader 28.62 / 29.70 / 28.30 ms a frame, 3.6% and 4.7% lower with them on (the
  rule wanted 10%), 24.44 / 24.60 / 24.52 fps. The map reads ~64,000 words a frame, 42% of them matrix words,
  and is held by the game thread (39 ms of game code in a 40.8 ms frame). Gone: the run loop in ge_state.cpp,
  the "List reader matrix runs" setting, `GeState::state_words()` and tests/reader_bench.cpp. Kept: the
  [reader] line's words a frame.
- The map's game code in that log, on its own by module (ms a frame): model 7.7-7.9 (0x089B1994 4.1-4.2 with
  ~1,100 channels a frame already by hand, 0x089B2DE8 1.7-1.9, 0x089B2974 1.1-1.2), graphics library 4.1,
  collision 2.7; 0x08867FEC about 2.0.
- A short build: no file in the fingerprint changed since 273's package.

## Test 273 (the list reader reads matrix runs in one loop)

Made on test 272 (kept: the collision module measured -45% to -52% of its own time, 2.0-3.5 ms a frame off;
no visible change in two replays).

- **Why**: test 272's log, Replay 17: the list reader at 25-36 ms of its core a frame (over 33 at the peaks:
  the game waits on sceGeListSync there), 53-58% of it reading command words, 700-860 draws a frame. The game's
  model drawer (0x089B2DE8) writes each bone as BOFS and 12 BONE words and the world matrix as WORLDN and 12
  WORLD words, so most of a model's words are matrix data, which the reader took one word at a time through
  its whole loop (the page check, the merge check, the shadow check, the dispatch).
- **ge_state.cpp**: a run of BOFS / BONE / WORLDN / WORLD words is read in one loop while it stays in the page
  and short of the stall; each word does exactly what its one-word case does (a bone word still ends a
  pending merged draw first). Off while a called list is being recorded for the compiler shadow or a list is
  traced. Switch: Engine settings "List reader matrix runs" (on). `GeState::state_words()` for the tests.
- **gxm_renderer.cpp**: the [reader] line adds the words read a frame and the share read in matrix runs.
- **tests/reader_bench.cpp** (new, CMake target portablekit_reader_bench): a battle-like frame (800 draws in
  called lists, two thirds skinned with 4-11 bones, merged draws before a world matrix) read with runs on and
  off: the draws (their matrices, versions, counts), the registers, the matrices, the write positions and
  the versions compared, with stalls anywhere (inside runs too), merging on and off, versions by change and
  by write. 160 lists, 0 differ. Planted faults all caught: no flush before a bone word in a run (80 of 160),
  the bone index masked to 6 bits (160), the stall ignored in a run (127), the world matrix's version not
  moved by WORLDN (80), the world matrix's last value dropped (160). On the PC the frame's reading went from
  0.57-0.68 ms to 0.36-0.39 ms (about 1.6x); the Vita's figure is this test's.
- **d012_camera.cpp**: the "List reader matrix runs" setting.
- Regenerates: vita/natives/tests/collision_test.cpp and .sh changed after 272's first package (the harness's
  default VFPU prefixes, NaNs compared as NaNs, the speed bench), and that folder is in the fingerprint; the
  natives themselves are 272's. ccache keeps it short. VitaSDK -O3 compile of the three changed files: no
  warnings at the build's settings.
- **Measuring** (rule fixed before the run): Replay 17 from the same point three times: "List reader matrix
  runs" on, off, on, watching the [cores] line's list reader ms a frame (every 5 s) over the same stretch
  (the 30 s a CPU profile covers, upper right tap, to mark it). Kept if the list reader's ms a frame is at
  least 10% lower with runs on than off in both pairs. The [reader] line's words a frame and matrix share say
  how much of the list is matrix data: the next step (the drawer writing a marker and a packet instead of the
  words, or fast cases for other commands) goes where that points.

## Test 272 (the stage collision module written by hand)

Made on test 271. The collision module's three queries rewritten (natives/REWRITE_COLLISION.md). In test 270's
profiles they took about 2.9 ms a frame with what they call (0x0889BEB0 2.3, 0x0889C708 0.6).

- **natives/d012_native_collision.hpp** (new), three natives behind "Hand-written functions" (on):
  - 0x0889BEB0, the ray test against the stage's collision grid (the battle camera's collision step, the
    ground probe and others), with the box test 0x088735E4, the face test 0x0889DC30 (test 203's arithmetic
    as a plain function), the hit record 0x088972C4, 0x0889740C, 0x0889D934 and the vector helpers in it.
  - 0x0889C708, the sphere test (called through 0x088978C4 / 0x08897924), with the sphere-against-face test
    0x0889DDBC and the cell test in it.
  - 0x0889CF04, the movement against the stage (steps no longer than the radius, up to five contacts a step,
    the two-plane case, the final ray back to the start), calling the other two as plain functions.
  The generated code made a runtime call per cell, per face and per vector operation, moved everything
  through the VFPU and kept every vector in its stack frame; the natives keep them in locals. A query with a
  callback keeps the generated code.
- **apply_hot_natives.py**: 0x0889BEB0, 0x0889C708 and 0x0889CF04 added to NATIVES.
- **stall_watchdog.cpp**: the CPU profile adds a line of time on its own by module (stage collision
  08897000-0889FFFF, model 089B0000-089BFFFF, graphics library 0899E270-089A5FFF), for this test's rule.
- **natives/tests/collision_test.cpp, collision_test.sh** (new): the generated functions against the natives
  on random stages, rays, spheres and movements, bit for bit (v0, pc, sp, s0-s8, f20-f31, C400/C410/C420,
  memory). x86 -O1 and -O3, ARM cortex-a9 -O3: 0 differ (numbers in REWRITE_COLLISION.md). Fourteen planted
  faults, all caught.
- Regenerates (vita/natives is in the fingerprint); ccache keeps it short. VitaSDK -O3 compile of the two
  changed units: no warnings.
- **Measuring** (rule fixed before the run): Replay 17 from the same point three times: "Hand-written
  functions" on, off, on, a CPU profile (upper right tap) each time. Kept if the collision module's time on its
  own (the [cpu-profile] module line for 0x08897000-0x0889FFFF) with them on is at least 30% below the off run
  in both pairs, and the camera and the fighters' footing look the same (no camera through walls, no one
  sinking, floating or passing through walls). Otherwise they go. (Off turns off the other natives too; the
  module's own figure is what is compared.)

## Test 271 (the lower right tap records the GPU profile; the snapshot on the lower left)

Made on test 270.

- **Test 270's log**: four CPU profiles (Replay 17 x3, Replay 20). Replay 17: the game thread 35.7 ms of a 38.3 ms
  frame, the drawing thread idle 40%, the display queue 1.2% of its time: limited by the game's code. Replay 20:
  the game thread 27.9 ms of 35.8, the game waiting 5.3 ms a frame on the renderer, the display queue 9.2%: held
  after the CPU (GPU or display); no GPU timing in this log (gpu n/a).
- **vita_platform.cpp**: lower right corner (x >= 1600, y >= 816 panel units): request_gpu_profile() (was the
  snapshot); lower left corner (x < 320, y >= 816): the memory snapshot; the rest of the left half still swaps
  the status screen and the game. Upper right: the CPU profile; right edge: the draw log.
- VitaSDK -O3 compile of vita_platform.cpp: no warnings. No regeneration.

## Test 270 (the upper right tap records the CPU profile; the hand-written evaluation always on)

Made on test 269.

- **vita_platform.cpp**: a tap in the upper right corner (x >= 1600, y < 272 panel units) now calls
  bench::request_cpu_profile_here() (5 s settling, then 30 s of the game's call chains, the [cpu-profile]
  lines: each function's ms a frame with its callees and on its own, the commonest call paths), as the
  Developer page's "Record CPU profile (30 s)" does. The GPU profile (test 257) has no tap now.
- **pmu.cpp**: the windows no longer alternate (the user: the alternation caused a hitch somewhere; test 267's
  log measured the evaluation by hand again, -12.5% a call, t -2.3, Replay 17). d012_fast_mask fixed at 12
  (0x089B1994's evaluation by hand and the volume prefetch), d012_fast_on 1; the counter lines stay.
- **d012_camera.cpp**: "Hand-written functions" (engine.natives) on by default (was off since test 209); a
  saved choice still wins.
- No regeneration (none of these files is in regenerate.sh's fingerprint). VitaSDK -O3 compile of the three
  files: no warnings.

## Test 269 (half-size glow layer removed)

- gxm_renderer.cpp/.hpp and vita_platform.cpp back to test 259's, with 267's flush_held and 268's hold choice applied
  again. Measured: no gain (EX finish 16.5-18.5 vs 15.5-17.8 fps; Replay 17 27.13 vs 27.21/27.41).

## Test 268 (HUD hold only when it can drop a depth write)

- 267 logs: character select 1175 held draws a frame, 0 dropped, drawer 95% busy (32 ms; test 146: 7-8 ms for 1177).
- `g_hold_on` per frame, from the frame before: set by a dropped depth write, or (not holding) by `note_unheld`
  seeing a depth clear whose rectangle covers an earlier candidate's in the same run (`g_hold_rects`, cleared at each
  flush point). Not holding: the draw goes to submit_draw at once. Log: held % of frames, draws drawn at once.

## Test 267 (HUD hold: no quadratic scan)

- Character select at 8 fps (log of 264): 633-882 held 2D draws a frame, 0 dropped depth writes, renderer 106 ms
  a frame in Stage::Queue. flush_held compared each candidate with every later held draw, min-z over vertices
  per overlapping pair.
- `hold` keeps `z_min` and the index of the last held depth clear; flush_held's inner loop ends there (no depth
  clear: no loop). Same decisions (PC check, 266882 random candidates, 0 different).

## Test 266 (glow layer: its own depth, drawn by the GPU)

- The user: have the GPU calculate the depth itself (265's no depth test was wrong).
- `glow_log` (end of submit_draw and repeat_draw): while `glow_logging()`, each screen draw with depth write and no
  drawn-buffer texture is copied (pixel masks all set, or a clear's flags cut to depth; versions xor bit 63 so no
  memo of the colour draw is taken), at most 2048 a frame (`g_glow_depth_full` then: no layer). A full-screen
  depth clear sets `base`.
- `glow_open` (submit_draw, before a layer's first glow draw): begin_scene(kLayerScene) with the layer's TILED
  depth stored (and loaded when the frame's last layer stored draws [base, upto)), then submit_draw of each kept
  draw from base or upto with `g_glow_replaying` (want forced to the layer). emit_draw: depth test as the draw's
  own again; a replay's nudge a quarter PSP step back. Flip: `glow_forget_depth`.
- Layer depth background = the screen depth surface's. Trim bounds for the layer: the screen's.

## Test 265 (glow layer: no depth test)

- The user (264): arcs still gone until the hits land; asked for the layer not to rely on depth. 264's check had
  passed every step (rows, low 24 bits, the byte read, later draws in the same scene), so the cause in the layer
  was not found.
- emit_draw: in kLayerScene the depth function is ALWAYS and depth writes off. The layer begins with `glow_clear`
  (glow_flat, colour 0). Removed: glow_depth_copy, glow_check and its passes, glow_depth_x/low/high, split
  scenes, kGlowDepthBack, g_depth_linear and the flip's re-layout: the screen's depth is TILED always.

## Test 264 (glow layer: later draws against the copied depth checked; split scenes)

- 263 log: "stored in rows, the depth in the low 24 bits" (8192/8192); glow_depth_x 1101/2048, glow_depth_low
  2048/2048 (used). The user: arcs gone until they hit, flicker, 17-18 fps at the finish.
- glow_check pass 3: after the copy, a depth-tested (GEQUAL, writing) slope 0.95 - 0.6x - 0.25y, in the copy's
  scene and in a second scene with force load; want max(copy, slope) within 256/16777215 at 99%. Same scene
  first, else split (`g_glow.split`: begin_scene opens a copy scene storing the layer's LINEAR depth, then the
  glow scene loading it), else off. Simulated: depth tested against the quad's raster depth (0.75) 1292/2048.
- Heavy-moment start also needs flip-to-flip over 40 ms (`kGlowSlowPeriodUs`); 263 log: on at a steady 30 fps.

## Test 263 (glow layer: the depth read checked at start)

- 262 log, a paused EX frame: glow layer 76 draws in 0.96 ms (and 2.32 ms another time) for the 20.7 Mpx the probe
  counts; on the screen such glow costs about 2 ns a pixel. The user's screenshots of that frame: burst present,
  burst gone. The X8U24_SD read (from Vita3k's texture code) was never checked on hardware.
- `glow_check` (end of `glow_ready`, at start): pass 1 draws depth 0.1 + 0.6x + 0.25y into a 128x64 LINEAR S8D24
  surface (force store, main memory, pre-filled 0xA5), finishes, and matches the words against six layouts (rows
  or 32x32 tiles; low 24, high 24, float). Pass 2 for each read (glow_depth_x: X8U24_SD; glow_depth_low and
  glow_depth_high: U8U8U8U8 bytes) runs the layer's program into a 64x32 surface read back the same way; the
  first with 99% of pixels within 16/16777215 of min(2x2) - kGlowDepthBack is used (format, tiled or linear
  texture, program). None: the layer is off with the reason logged.
- t263 (PC): the CPU side on synthetic words of every layout; each found, a read one texel off gives 0 right.

## Test 262 (glow layer: all of a moment's glow or none; the switch live)

- The user: the flicker is gone with the switch off. 261 log, 128.3 s: 3.09 layers a frame of a cap of 4, 137 of
  259 candidates in the layer, so effects alternated between half and full size from frame to frame.
- `glow_takes`: no per-frame cap; a frame wanting a 9th layer (kGlowMostOpens 8) ends the moment (`ended`), which
  then stays off until 30 frames in a row at or under 25 ms flip-to-drawn.
- The flip re-lays out the screen's depth (rows or tiles) when the switch changes, so it no longer needs a
  restart (the user's log: switched on mid-session at 166 s, on 61% of frames at 383-390 s with 0 draws).
- Log line: most layers in one frame, moments ended for too many.

## Test 261 (glow layer: built at start, heavy moments only, background kept on the screen)

- 260 log: "no memory for d012_glow_depth" then the shader compiler loaded and glow_depth built at 129.5-130.05 s,
  561 ms without a frame. `glow_ready` now runs at the end of init; layer memory is USER_RW_UNCACHE; the shader is
  `glow_depth_b` (new source, new cache name). The composite's fragment program is looked up when drawn, since
  that cache is per multisampling mode and init runs with 4x on.
- 260 turned on from one slow frame (the hitch) and the off rule (30 frames under 16 candidates) never fired in a
  fight (15-230 candidates a frame). Now on after 3 frames in a row with flip-to-drawn over 50 ms and 16+
  candidates; off after 30 in a row at or under 25 ms.
- `glow_takes` needs `display_scenes >= 2`: the EX background dome (1200- and 1488-vertex additive passes over a
  depth-writing pass of the same mesh, screen#1) stays on the screen.
- glow_depth_b writes the 2x2 farthest depth minus 1/(4*65535).

## Test 260 (glow at half size in heavy moments)

- 258b's profile of Replay 20's EX finish (330.7 s): 62.9 ms on the GPU, screen#4 37.5 ms for 17.7 Mpx, 465 draws,
  461 GPU-vertex. Of the top 15 batches, 6 of the 7 GPU-vertex ones on screen#4 are As*src + 1*dst with depth
  test on and write off; 2 of screen#1's (sky) are too.
- `glow_takes`: GPU-vertex, not through, not clear mode, blend add with destination fixed 0xFFFFFF and source
  As, 2As or fixed 0xFFFFFF, no depth write, no pixel mask. Such draws go to scene -5, a 480x272 A8B8G8R8 layer
  with its own S8D24 depth; on opening, a full quad writes colour 0 and depth = min over 2x2 of the screen's
  depth (read as X8U24_SD from the screen's depth, now LINEAR when the layer is wanted and MSAA is off).
- The layer is added (One/One, RGB) onto the screen at the next screen scene, at the flip, a block transfer or
  a read of the screen, so draw order is kept.
- On when the last frame's flip-to-drawn was over 50 ms and it had 16+ candidates; off after 30 frames under 16.
  At most 4 layers a frame. 0 candidates in the 18 battle frames of the 9 existing draw logs.
- Settings row `render.glow_half`. Log line "glow at half size (heavy moments)".

## Test 259 (the automatic draw logs out)

Made on test 258.

- **The logs** (two 258 runs, 251, 253, 256): Replay 17's longest mid-fight frame, 133-167 ms at 33-38 s in, is
  "effect draws (slow frames)": three frames over 45 ms in a row (with over 300 draws) started a two-frame draw log
  of every 2D draw, draw into another buffer and read of a drawn buffer, written as it went. A first palette read
  did the same ("effect draws: the next two frames' ..."). Once a session each.
- **flip**: both triggers removed, with g_slow_logged, g_palette_this_frame and g_effect_logged. The draw log is the
  tap's alone (request_draw_log: every draw of the next three frames).
- VitaSDK (GCC 15.2.0) -O3 compile of gxm_renderer.cpp: no warnings. Not run.

## Test 258 (the screen's 2D draws held to the end of the frame; HUD depth writes dropped where nothing reads them)

Made on test 257.

- **Why** (test 256's logs): the HUD is ~185 alpha-tested, depth-writing 2D draws a frame plus 84 one-pixel strips
  with vertex alpha 0. Alpha test with depth write is the GPU's slowest kind of draw (test 254: about 5 ms a frame
  for these). The HUD layers itself by depth, so its depth writes cannot all go (256 broke the health bars and the
  EX Burst background that way).
- **submit / submit_repeat**: a draw to a shown buffer, 2D (through), with its vertices made here, is held in g_held
  (copied: the drawer reuses its DrawCall). Any other draw, block_transfer and flip send the held ones first
  (flush_held), in order. A held draw that draws nothing (draws_nothing: not a clear, alpha test "greater", texture
  function modulate or no texture, vertex or material alpha 0 throughout) is left out.
- **flush_held**: a held draw that is alpha-tested, blended, writes depth and has one depth is drawn without depth
  write when a later held clear with the depth bit, its rectangle within its scissor, contains the draw's (within
  its scissor) before any held draw that overlaps it (1-pixel margin) and tests depth with a result that could
  differ (not always/never; GEQUAL with a depth below the draw's; GREATER with one not above). Otherwise, and when
  the held draws run out first, it keeps it.
- **Checked**: the decision loop, copied from gxm_renderer.cpp and compiled on the PC, on test 256's Replay 17 draw
  log (two frames, full-screen scissors assumed: the log has none): 145 of 185 dropped, 40 kept per frame, the same
  draws as a separate Python model; 84 a frame left out as drawing nothing.
- The log: "HUD (2D draws held to the end of the frame): ... without depth write, ... kept it; ... left out".
- VitaSDK (GCC 15.2.0) -O3 compile of gxm_renderer.cpp: no warnings. Not run.

## Test 257 (test 256's depth-write rule out; GPU profile on the upper-right tap)

Made on test 253. Tests 254-256 (not in this tree): 254 measured, on probe frames, the screen's blended,
alpha-tested, depth-writing draws with depth write off or alpha test off (GPU frame 32.1 -> 26.2 / 25.8 ms, Replay
17); 255 turned depth write off for such 3D draws with CPU vertices (it hit none); 256 for such draws 2D or 3D.

- **Test 256's logs**: the rule ran (415-460 draws a frame) and took the GPU frame from 31.9 to 26.9 ms in Replay
  17. The draw log (logB, 80.66 s, Replay 17) shows what it hit: 269 draws of the frame, all 2D with a fixed small
  depth (0-56), blended (2/3 or 2/10), alpha test > 0, depth write on: the HUD (bars at y 254-270, gauges at x
  465-480 and 0-16, frames, the 1-pixel strips at z 0/1). The HUD's parts are layered by depth, so the health bars
  lost their damage trail, and the EX Burst background froze in the first replay. Test 254's gain was this HUD.
- **vita_platform.cpp**: tap in the upper right corner (x >= 1600, y < 272 panel units): request_gpu_profile();
  the right edge between the corners: request_draw_log(3); lower right: snapshot. The header's description of the
  taps updated.
- VitaSDK (GCC 15.2.0) -O3 compile of gxm_renderer.cpp and vita_platform.cpp: no warnings. Not run.

## Test 253 (the off-screen copy cut to what the buffer reaches; this frame's copy read first)

Made on test 251 (test 252's swizzled textures left out: Replay 17 and 20 profiles, screens #4/#5 ns a pixel
2.21/2.41 and 1.98/2.25 in 251, 2.34/2.47 and 1.96/2.24 in 252; decoding 60 -> 88 ns a texel).

- **The profiles (251)**: every fight frame, the shadow buffer 0x0CC000 is drawn into itself (draws 978-981 of the
  test 245 draw log: four 2D strips halving it), so it is copied: 1.95 ms a frame (Replay 17), 2.15 (Replay 20).
  The copy was the surface's 1024 x 1024; its draws reach 1024 x 544.
- **feedback_copy**: an off-screen buffer's copy covers what its draws reach (reach_x, reach_y: everything drawn
  into it since it took that buffer), on the smallest target that holds it (128 or 256 square, 512 square, 1024 x
  544, else the whole surface), as begin_scene fits its scenes. feedback_w / feedback_h: the part copied; a copy
  that no longer covers the reach is made again.
- **gpu_copy**: the copy's render target by its size.
- **submit_draw**: a draw reading the off-screen buffer it draws into reads this frame's copy when what it reads is
  not drawn over since and the copy covers the reach, before reading the buffer itself. Draws 980 and 981 read it
  directly before; 980's read (with its margins) met 981's strip, so 981 began a scene of its own (0.39 ms in the
  Replay 20 probe).
- VitaSDK (GCC 15.2.0) -O3 compile of gxm_renderer.cpp: no warnings. Not run.

## Test 251 (0x089B1994's channel evaluation written by hand; measured in paired windows)

Made on test 250. The plan and the paths: vita/natives/REWRITE_089B1994.md.

- **d012_native_089B1994.hpp, evaluate_native** (bit 3 of d012_fast_mask): each channel's keys,
  interpolation and write as plain C++ instead of the generated statements. Half-float keys; the key
  search (forwards and backwards from the cursor, exact key times, no next key) on integers and floats,
  the cursor, s0/s2/s4/s6/s7 and hi/lo (the madd) left as the statements leave them; interpolation types
  0, 1 (lerp), 4 (slerp: the near-equal, near-opposite and full paths) and the types that keep C000;
  target kinds 72, below 76 and 76 and up with the flags, bone[66], slot weight and bone[200]; the plain
  write and the weighted one (bone + (value - bone) * weight). The VFPU lanes these paths use (0-31) are
  a local array with constant indices; at the end only the lanes the statements write go back to the
  context, with their values, and the prefixes and condition codes as they leave them. Declines before
  any write (the statements run) for float keys, types 2 and 3, kinds 73 and 74, kind 75 with a weight
  below 1 and pending VFPU prefixes.
- **Verified** (vita/natives/tests/native_eval_test.cpp, new): every case on two copies of one state,
  the statements against the native; compared bit for bit the 64 KiB memory window, all 128 VFPU
  registers, the VFPU control, hi, lo and the loop's s registers. Random channels: half and float keys,
  0-8 keys of 3-4 values, unit quaternions near and far apart, random halves (NaN, infinity, denormal),
  types 0-15, kinds 70/72/73/74/75/76/77/78/100, weights 1/1.5/0.5/0.25/0.999/inf/NaN/0/-1, the time
  anywhere, on a key, before the first, NaN. x86 -O1: 12,332 compared, 0 differ; x86 -O3, three seeds:
  91,414 compared, 0 differ (10,969 full slerps); ARM (qemu-arm -cpu cortex-a9, -O3), two seeds:
  36,441 compared, 0 differ. Planted faults (a VFPU lane, the bone's value, s4) caught in 4,460-9,567.
- **On the PC** (callgrind, the same channels as the profile): a slerp channel 1,509 instructions with
  the statements, 657 by hand; a single-key channel 497, 321. (The statements' cost: the VFPU's generic
  vh2f, prefixes read at run time, every value through the context.)
- **pmu.cpp**: the windows alternate the generated evaluation (mask 4) and the one by hand (mask 12),
  the volume prefetch on in both; the [anim] line counts channels evaluated, taken by hand and
  declined. Without the plugin: mask 4 (by hand off).
- **The rule, fixed before the run**: a gain only if 0x089B1994's paired mean cycles a call is lower by
  hand with t below -2, on the map and on Replay 17 both.
- VitaSDK -O3 compile of generated_unit_0107.cpp (with the native) and pmu.cpp.

## Test 250 (the white-flash draw log removed)

- **Test 249's log** (replay 17): the EX Burst background moves and the floor is
  clean (the user). Test 248's once-a-session draw log after a white
  full-screen flash fired at 21.5 s on a menu flash, a minute before the first
  battle: a pause and pictures of a menu.
- **Removed** (the user's call): g_white_flash_log_at, the white-flash check and
  the request_draw_log(2) it made. The flash timeline lines stay.
- VitaSDK -O3 compile of gxm_renderer.cpp.

## Test 249 (PSP depth ties always on: the switch removed)

Made on test 248.

- **The switch removed** (the user's call): g_psp_ties_wanted, psp_ties() /
  set_psp_ties() and the "PSP depth ties" setting. The depth move of test 248
  (kNudgeStep, a 64th of a PSP step per depth-writing draw of the frame's
  first screen scene, at most kNudgeMost = 16) now applies to every screen draw
  with a depth test, always.
- VitaSDK -O3 compile of gxm_renderer.cpp and vita_platform.cpp.

## Test 248 (PSP depth ties: a quarter of a step at most; the EX Burst logged by itself)

- **The user** (tests 246 and 247): the EX Burst background stands still with
  test 246's "PSP depth" on and moves with it off; with test 247's ties on it
  stands still. Both let a later layer win against an earlier one up to one
  (246: rounded to the nearest step) or two (247: 32 x 1/16) PSP depth steps in
  front of it. The PSP truncates depth, so layers a fraction of a step apart
  stay apart there.
- **The nudge** (gxm_renderer.cpp): kNudgeStep a 64th of a PSP step, at most 16
  a frame (kNudgeMost): a quarter of a step in all.
- **The EX Burst logged by itself**: a full-screen flash whose colour is white
  (rgb 0xFFFFFF), the first of a session, asks for the draw log
  (request_draw_log(2): every draw, the screen's picture after each scene) 45
  frames after it begins.
- Checked: gxm_renderer.cpp and vita_platform.cpp compile against the VitaSDK's
  own headers with no new errors or warnings. Not built with VitaSDK, not run.

## Test 247 (PSP depth ties: later layers in one plane win, at no GPU cost)

Made on test 245 (test 246's "PSP depth" left out).

- **Test 246's log**: "PSP depth" on from 52.6 s fixed the floor (the user)
  but the game waited on the renderer 17-48 ms a frame in fights (125-191 s),
  14-18 fps; the EX Burst background stood still (the user). A program writing
  its own depth leaves the GPU no hidden-pixel removal for that draw.
- **PSP depth ties** (gxm_renderer.cpp, "render.psp_ties", on by default): every
  screen draw with a depth test of greater (or equal) gets a clip-depth move of
  kNudgeStep (2 / (16 x 65535): a sixteenth of a PSP depth step) times the
  depth-writing screen draws of the frame's first screen scene before it (at
  most 32: two PSP steps); less (or equal), the other way. GPU vertices: in the
  depth row's offset of the clip matrix (gpu_uniforms; its block rebuilt when
  the move changes); CPU vertices: z + move x w as they are copied for the GPU.
  Off-screen draws are not moved. The count restarts each frame.
- Checked: gxm_renderer.cpp and vita_platform.cpp compile against the VitaSDK's
  own headers with no new errors or warnings. Not built with VitaSDK, not run.

## Test 245 (a picture of the screen after each of its scenes)

- **Test 244's log**: the EX Burst flash fades (the user: fixed). On Edge of
  Madness (Omega) the floor at the bottom of the screen shows a mosaic once the
  battle HUD is up (screen pictures 11-13; off-screen picture 0 at 0x1A4000 is
  the game's smaller copy of such a frame).
- **Not test 244's change**: in the logged frames the draws it can change are
  2D draws without vertex colours: the screen copies (material white either
  way), the clear of the 60 x 34 glow buffer (drawn over completely right after)
  and the two glow overlays over the whole screen. Every clear-mode draw in the
  log has vertex colours.
- **Locked to the GPU's tiles**: every block edge of the mosaic is at a multiple
  of 32 screen pixels (the Vita GPU's tile), in the bottom five tile rows only,
  the same in all three pictures. The frame is drawn in four screen scenes; the
  stage pieces with main-memory textures (draws 404-464 of frame 13) come in
  the second and test against the depth the first left. Lava showing through
  in whole tiles fits depth lost in those tiles between scenes; not shown yet.
- **gxm_renderer**: in a tapped draw log, each screen scene's end is logged
  ("screen scene N ends after draw D") and the screen is written as
  draw_log_<frame>_pass_<N>.ppm (after sceGxmFinish). The off-screen pictures
  share the frame numbers.
- **draw_prep.cpp / vita_platform.cpp**: set_unlit_material() and its switch
  "2D shapes in the game's colour" (Developer page, on, not saved): test 244's
  change off restores test 243's colour choice.
- VitaSDK -O3 compile.

## Test 244 (2D draws without vertex colours drawn in their material colour)

- **The EX Burst white**: test 240's pictures of the flash frames whose
  material colour is 0xAAAAAAAA, 0x99999999 and 0x88888888 have pure white
  pixels (255, 255, 255): the rectangle was drawn opaque white every frame and
  never faded. It has no vertex colour, so its colour is the material colour,
  but the 3D scene before it leaves the lighting enable on. draw_prep took the
  material colour only when lighting was off, and otherwise the vertices'
  default colour, white. A 2D (through-mode) or clear-mode draw is never lit,
  so it now takes the material colour whatever the lighting enable says.
- **draw_prep.cpp**: use_material = no vertex colour and not lit (was: no
  vertex colour and the lighting enable off). Lit draws are unchanged.
- **Test 243's switch removed** ("Leave out 2D shapes past the edge"): the
  guess it tested was wrong.
- VitaSDK -O3 compile.

## Test 243 (a test switch: 2D shapes reaching past the drawing area left out)

- **Test 242's timeline**: Cloud's EX Burst flash (124.19 s) is full white one
  frame, then 0xEEEEEEEE ... 0x22222222, one step a frame, 0.44 s in all, as
  the game asks at its 30 fps. The user: the white is what should not be there;
  the PlayStation Store copy shows a blink. What is left between the two: what
  the flash fades into. Test 239's pictures: the scene copied in the middle of
  the frame is dark; after the light-ray quads (2D, rotated, up to 708 x 707,
  vertices at x down to -252 and y up to 756) the frame is a pale lavender
  wash. The HUD's 2D draws all stay inside 0-480 x 0-272.
- **gxm_renderer**: set_cull_outside_2d(): 2D draws with a vertex below 0 or at
  4096 and up are left out (counted in the log). A guess to test, not a known
  GE behaviour: whether the GE draws such primitives is not traced here. The
  tap's draw log also lists each vertex (position, uv, colour) and the
  primitive of draws of up to 8 vertices.
- **vita_platform.cpp**: the switch is "Leave out 2D shapes past the edge" on
  the Developer page, off, not saved.
- VitaSDK -O3 compile.

## Test 242 (the EX Burst flash timed)

- **Test 241's draw logs**: the full-screen flash rectangle has the depth test
  off, the stencil test off, every channel written (no write mask), blend
  source alpha; vertex z 0 against a depth range of 10000-50000, which every 2D
  draw of the logs has too (the HUD included), so not something that keeps it
  off. Its colour went 0xBBBBBBBB, 0xAAAAAAAA, 0x99999999 and 0x99999999,
  0x88888888, 0x77777777 in two taps (down 0x11 a frame; test 240: 0xFFFFFFFF
  for three frames). So nothing in this frame keeps it off the picture on a
  PSP either; how long it lasts is what is left to compare.
- **The ray atlas** (0x08C73A70, CLUT8 128x128 with the 8888 palette at
  0x08C77AC0, decoded from test 238's snapshot): a linear HUD atlas (digits,
  arrows, a soft glow, a streak); the large quads draw the soft parts. Mean
  alpha 63 over all of it.
- **gxm_renderer**: every frame with a full-screen one-colour 2D rectangle logs
  one line: its colour, blend, the time since the flash began and the frame
  (at most 400 lines a session).
- VitaSDK -O3 compile.

## Test 241 (the EX Burst white is the game's full-screen flash: depth and stencil logged)

- **Test 240's draw logs** (four taps): the white is one draw, after the 3D
  scene and before the HUD: a 2D rectangle over the whole screen (0-480 x
  0-272), texture off, no vertex colour, so drawn in the material colour,
  alpha blended. Its material colour: 0xFFFFFFFF for at least three frames
  (467.9 s), then 0xEEEEEEEE, ... 0xAAAAAAAA, 0x99999999, 0x88888888 (down
  0x11 a frame). The renderer draws it as asked, over everything: 93% of the
  shown pixels above 240. The user's report from the PlayStation Store copy:
  a flash, not a white screen. The light-ray quads' atlas (0x08C73A70,
  palette 0x08C77AC0 format 3) is 54% clear, 13% opaque over all its texels.
- What could keep such a rectangle off most of the picture is a test the log
  did not show: depth (its z against the scene's) or the stencil, which the
  renderer does not draw yet (the GE keeps it in the frame buffer's alpha).
- **gxm_renderer**: each logged draw also gets a "tests" line: depth test,
  function, write, range, the vertices' z; stencil test, function, reference,
  mask, operations; clear mode; the colour and alpha write masks.
- VitaSDK -O3 compile.

## Test 240 (Cloud's EX Burst: the brightening is in the light-ray quads; their palette's alpha logged)

- **Test 239's pictures** (D012.zip: three frames, 326.5 s): the shown frame is
  a pale lavender wash (mean brightness 199 of 255, 35% of pixels above 240)
  with light rays; the quarter-size copy of the screen the game takes in the
  middle of the frame (draws 60-63, off-screen 0x0CC000) still shows the dark
  cloudy backdrop. So the brightening comes after it: the zoom blur passes
  (64-67) draw that dark copy back, draw 166 adds nothing (vertex alpha 0),
  and the rest are large rotated quads (176-234, up to 708 x 707 pixels) with
  the paletted texture 0x08C73A70 (CLUT8, colour doubled, vertex colours grey,
  teal, blue and red, alpha blend; 234 added). Blend handling for the
  frame's draws (reverse subtract 55-58, fixed factors) checked in
  plan_blend/blend_factor: as the GE does.
- **gxm_renderer**: the draw log gives each paletted draw its palette's address,
  format and loaded size, and what its texels' alpha comes to through it
  (index histogram: mean, clear and opaque shares). D012_SKIP_TEXTURE=<hex
  address> in env.txt leaves out every draw with that texture.
- VitaSDK -O3 compile.

## Test 239 (the label's drop shadows; draw logs with pictures; the snapshot tap moved)

- **The user**: the CPU Select label should look like Player Select's, drop
  shadows included. Measured on the user's screenshot: LOOK's stems rgb(197,
  208, 248), the look white, each over a near-black shadow 2 pixels right and 2
  down (soft under LOOK, hard under the look).
- **screen_text**: a style's drop shadow has an offset and a softness (a box
  blur of 0 to 2 pixels); the margin makes room for it.
- **d012_costume.cpp**: LOOK in that lavender, shadow (2, 2) soft; the colon
  and the look white, shadow (2, 2) hard; both rgb(16, 16, 28).
- **Test 238's draw log** (Cloud's EX Burst, 293.59 s, 640 draws a frame): no
  full-screen draw adds white by its colours; the full-screen passes that do
  show are a zoom blur (draws 59-67: the screen copied to a quarter-size 8888
  buffer at 0x040CC000, stride 128, then drawn back four times at alpha 0x80,
  0x58, 0x20 and 0x30 added). The 1.3 s freeze at 295.5 s was the tap's own
  snapshot: its 24 MB write held a 48 KiB memory stick read (sceIoReadAsync,
  1277 ms).
- **gxm_renderer**: a draw log also writes each logged frame's shown picture
  and, once the GPU has drawn them, its off-screen buffers, to
  ux0:data/D012/draw_log_*.ppm (on threads of their own).
- **vita_platform.cpp**: upper right corner: draw log and pictures; lower right
  corner: snapshot.
- VitaSDK -O3 compile of the changed units.

## Test 238 (a tap logs every draw of the next three frames: Cloud's EX Burst white screen)

- **The user**: Cloud's EX Burst still turns the screen white for about a
  second after its button prompt. Test 236's log has no marker of the moment;
  its one slow-frame dump (457.65 s) shows full-screen 2D draws (a CLUT8
  overlay into the screen, an off-screen copy and a reverse-subtract pass) but
  not their colours, and may be another moment.
- **gxm_renderer**: request_draw_log(frames): from the next flip, every draw of
  that many frames (at most 8) is logged, with a second line each: texture
  function, TCC, colour doubling, vertex colours' rgb and alpha range,
  material colour, alpha test, clear mode.
- **vita_platform.cpp**: the upper right corner tap asks for three frames of it
  before the snapshot.
- VitaSDK -O3 compile of both units.

## Test 237 (the CPU Select label at Player Select's size)

- **Test 236**: everything worked (the user's report; the serif face is
  FTT-Matisse Pro Latin, font 14). Measured on the user's screenshots: Player
  Select's "LOOK" capitals 16 pixels tall and 68 wide, the look's 15.5 tall;
  test 236's 12 and 13 (the size asked is the 'L' bitmap's, which is taller
  than its ink).
- **d012_costume.cpp**: the label asked at 20 (LOOK) and 16.5 (the colon and
  the look). VitaSDK -O3 compile.

## Test 236 (Identical costumes setting; Settings pages; CPU Select prompt, label and sound)

- **Test 235's log**: CPU Select recognised before and after battles; the CPU's
  record keeps its look (costume 10 in the battle record). With "an assist like
  the CPU's look", the same-look check (0x088FB434) still gave the player's
  assist the next costume: test 235 kept only the CPU's look.
- **d012_costume.cpp**: "Identical costumes" (Game page, key
  game.identical_costumes, on by default): the same-look check changes
  nothing, through the existing hook at 0x088FB934 by return address (a
  replacement costume is the row's own, 0x088FB4CC and 0x088FB578, s2 the row;
  a comparison looks up character 0, 0x088FB508 and 0x088FB590). The setting
  arms the hook (d012_costume_choice counts it), so no new hook and no
  regeneration. The battle log line has the assist row too.
- On CPU Select: "LOOK" in the console's bold serif PSP face (found with
  sceFontFindOptimumFont), ":" and the look in the game's font, where Player
  Select draws them; the prompt "[square badge] Look" at the top right, the
  badge drawn (a dark disc, a light rounded square). Square plays the game's
  menu sound 0x088D4BF4(0) at the next pad read (call_guest before the read);
  D012_LOOK_SOUND in env.txt picks another id, -1 none.
- **screen_text**: styles (face, ink, shade colour and strength, right
  alignment), badges, 8 slots. **vita_pgf_font**: serif_metrics/serif_render.
- **Settings**: the top page is Cheats, Game, Display and system, Developer;
  toggles go to a page by key (camera., game., system.cross_confirms: Game;
  render., system.: Display and system; the rest: Developer, with the
  measurements that were on the top page). Each row reads "Name:  On" over one
  plain help line; test numbers out of the help texts. "Set the clocks" is
  "Full speed clocks".
- Not found: the white screen after Cloud's EX Burst prompt (nothing in the log
  marks the moment).
- Checked (x86) on the snapshots: the screen decoding as in test 235; the
  same-look rules on test 230's battle snapshot, on and off. VitaSDK -O3
  compile of every changed unit.

## Test 235 (CPU Select by the select screen's phase; the same-look check; the record's costume)

- **Test 234's logs and snapshots**: the swap works (CPU Terra loaded in DLC 2,
  then DLC 8). In the session before, the game's same-look check (0x088FB434)
  put CPU Lightning back to costume 1: the player's assist was Lightning in DLC
  6, the look chosen for the CPU. The VS screen's portrait stayed the default:
  the record's costume (+0x1059) is still 0xFF (the builder at 0x088FA3xx
  stores its s1 there after the lookup). 0x08B8DAB4 was 0 on Player Select in
  one session and 4 on CPU Select after a second battle.
- **d012_costume.cpp**: the select screen object at 0x09705540 (its +0x28 is
  the workspace 0x097055C0) has 6 at +4 on every CPU Select snapshot and 2 on
  two of the three Player Select ones; CPU Select = that 6 and 0x08B8DAB4 not
  1 (the third Player Select snapshot has 1 there). Both are logged.
- The hook: from the record builder (return address 0x088FA3D8) it also sets
  s1 to the look, so the record keeps it; from the same-look check it keeps
  the chosen look (the replacement costume at 0x088FB4CC is the look; an
  assist in the look, looked up at 0x088FB508, becomes character 0, so -1,
  never equal). Each is logged.
- Checked on all snapshots (x86): every CPU Select one and both confirmations
  recognised (one at the cursor's first cell in row 1 after the second battle),
  Player Select, the stage screen, a snapshot taken during the change of
  screen, other menus and the battles not; the hook rules on test 230's battle
  snapshot. VitaSDK -O3 compile of the unit.

## Test 234 (the cursor's grid row; CPU Select by Player Select's panel)

- **Test 233's log and snapshots**: the user played Terra (11, P_SIX100) against
  Shantotto (21, P_GST100) and pressed Square on Shantotto; the log has every
  Square on a top-row character. W+0x608 is the cursor's column only; its row
  is W+0x60C (snapshots: column 5 row 1 -> cell 15 -> layout row 11, Terra; the
  layout row is also at W+0x5FC). Every row gave the top row's character, so
  the label named the wrong one and the look went to it. 0x08B97B98 is 2 with
  the cursor on the player's own character (Lightning: no label); 0x08B979F4
  is 1 on CPU Select after a battle (no label there).
- **d012_costume.cpp**: the cell is grid row * 10 + column. CPU Select = the
  select screen's list present and the u16 at 0x08B8DAB4 = 0 (1 on Player
  Select in all three of its snapshots, all with the cursor on Lightning; 0 on
  every CPU Select one, before and after a battle). The old words are logged.
  Every hook call while a look is chosen is logged (24 after each overlay
  change), and both side records when the battle overlay comes in.
- Checked on all 20 snapshots (x86): Vaan, Laguna, Terra (twice, one after a
  battle), the first cell of row 1 (character 1) and both confirmations
  recognised; Player Select, the stage screen and the battles not. VitaSDK -O3
  compile of the unit.

## Test 233 (CPU Select recognised by the side being chosen)

- **Test 232's log**: the u16 at 0x08B977C4 (tests 231, 232's "step") follows
  the cursor, not the screen: on CPU Select it was 2 on Vaan and 1 on every
  other character, so only Vaan got the label. The layout rows decoded right
  (row 0 Lightning 31, 1 Vaan 30, 2 Laguna 27).
- **d012_costume.cpp**: CPU Select (and its confirmation) is now the u16 at
  0x08B979F4 = 2 and the u16 at 0x08B97B98 = 1 (Player Select: 1 and 2), found
  by comparing the snapshots of both screens (tests 227, 230, 232: three Player
  Select, three CPU Select, two confirmations, the stage screen, battles). Both
  are logged with the rest.
- Checked on all 18 snapshots (x86): the three CPU Select ones (Vaan, Laguna,
  Yuna) and both confirmations recognised; Player Select, the stage screen and
  the battles not. VitaSDK -O3 compile of the unit.

## Test 232 (test 231's costume label and snapshot tap did nothing: logged)

- **Test 231's log**: no [costume] line after the install line, although Square
  reached the game (it changed the player's own look on CPU Select), and no
  snapshot. Test 230's log has no Square line either.
- **d012_costume.cpp**: what the screen's memory says (overlay word, step, the
  layout list's head, cell, its flags and row, the character) is logged at
  every Square and whenever the decoded cursor changes. On CPU Select, with a
  character decoded, Square is taken out of the game's pad buffer (the game
  used it for the player's look).
- **screen_text**: set() says whether the line has pixels; the costume code
  logs once if not.
- **vita_platform.cpp**: the touch screen is looked at every 20 ms (was 100 ms,
  so a quick tap could fall between two looks); every new touch is logged with
  its position. The status screen is still drawn every 200 ms.
- The snapshots decode as before (x86). VitaSDK -O3 compile of the changed units.

## Test 231 (the CPU's look on CPU Select, shown on screen; the snapshot tap moved)

- **port-src/port/host/d012_costume.cpp**: Square steps a look only on CPU Select
  (overlay 2, step u16 0x08B977C4 = 2), for the highlighted character only
  (workspace 0x097055C0: cell +0x608, its row at cell+4, the character at layout
  0x08A864D0 + 12 * row + 8; manikins and Chaos skipped). Each character keeps
  its own look: Normal, Alt 1, Alt 2, the DLC looks with a fighter row, Normal
  again. The hook gives a CPU (costume 0xFF) its character's look.
- **PortableKit/host/platform/screen_text.cpp** (new; vita.cmake): up to four
  lines of text in the game's font, blended into the shown picture after the
  GPU has drawn it (gxm_renderer.cpp, display_callback). The costume code sets
  "LOOK : <name>" at (288, 178) on CPU Select and its confirmation step, and
  clears it elsewhere.
- **vita_platform.cpp**: the snapshot tap is now the front touch screen's upper
  right corner (screen x 800-959, y 0-135); the rear touchpad is no longer read.
- Checked on the user's snapshots (x86): CPU Select step 2 with Vaan (30) and
  Laguna (27) highlighted, the confirmation step 3; the hook on a battle
  snapshot. VitaSDK -O3 syntax check of every changed unit.

## Test 230 (the CPU opponent's costume)

- **port-src/port/host/d012_costume.cpp** (+ .hpp, CMakeLists, d012_hle.cpp; manikins skipped): Square
  in the menus (overlay word 0x089DD4C0 = 2) steps d012_costume_choice; the hook
  swaps a CPU's costume 0xFF for the choice-th other costume with a fighter row
  (objentry.bin as 0x08846CCC tests a row). Assists and explicit costumes untouched.
- **vita/perf/hooks.txt, vita/natives/d012_costume_hook.hpp**: replace hook at
  0x088FB934 (returns 0 always; resume 0x088FB9A0 unused).
- Checked against test 228's battle snapshot (x86); VitaSDK -O3 compile of the
  hooked unit, d012_costume.cpp, d012_hle.cpp.

## Test 229 (test 228 measured; the fast paths one at a time; fewer counter brackets)

- **Test 228's log**: the volume loop a gain (0x08992C28 -19,424 +- 5 cycles a call;
  the frame -259,000 +- 44,000 cycles, paired, map); the animation fast paths a loss
  (0x089B1994 +5,098 +- 200 cycles a call, instructions unchanged).
- **d012_volume.hpp**: always on with the hand-written functions; a pld 128 bytes
  ahead under bit 2 of d012_fast_mask.
- **d012_native_089B1994.hpp, make_evaluate.py, _evaluate.inc**: the single key under
  bit 0, the slerp under bit 1; counters (d012_anim_counts) of channels, single keys
  taken and each decline reason, slerps reached and taken.
- **pmu.cpp**: windows in turns of four (none, single key + prefetch, none, slerp +
  prefetch), named in [pmu-fn]; an [anim] line every report. Without the plugin:
  mask 0 (the animation fast paths off; the volume loop on, without the prefetch).
- **pmu_functions.txt**: 0x08867FEC, 0x0889BEB0, 0x089B2DE8 and 0x08841604 out (two
  system calls a measured call; 435 pairs a frame on the map).

## Test 228 (the PCM volume loop in NEON; the counters read in 16-bit pieces)

- **vita/natives/d012_volume.hpp**: 0x08992E30-0x08992E9C (the volume loop of
  0x08992C28) as a replace hook resuming at 0x08992EA0: vld2/vmovl/vcvt/vmul/
  vcvt/vmovn/vst2, eight stereo frames at a time, a scalar tail; a0-a3 and
  $f12-$f14 left as the generated loop leaves them. Declines for a non-finite
  volume, an odd or wrapping buffer, frames overlapping s2+40..s2+55.
  Addresses as the generated code forms them (base masked, then the offset).
- **tests/volume_test.cpp** (+ volume_prelude.h: guest RAM masked to 64 KiB,
  volume_iteration.inc: the generated statements): 20,000 cases, x86 and ARM
  under qemu-arm -cpu cortex-a9: 0 differences; planted faults caught.
- **pmu_plugin/main.c**: commands 7 (version 2), 8 (latch this core), 9 (a
  latched value's 16-bit piece), 10 (a slot figure's 16-bit piece); command 2
  stays for older games. **bench/pmu.cpp** uses them, and refuses an older
  plugin with a log line.
- **pmu_functions.txt**: 0x08992C28 (slot 8).
- Compiled for ARM at -O3: generated_unit_0099.cpp with the hook, pmu.cpp, the
  plugin (VitaSDK).

## Test 227 (snapshots by the rear touchpad, compared on the PC)

- **Test 225's snapshots** (the user's D012.zip, test 226's build): 4 written
  (344.7-400.6 s), then the comparison until 439.6 s (580 bytes "follow the
  costume"); the presses for the second and third characters fell in it and
  were ignored. SELECT switches the equipment set in character select: with
  L + R + SELECT at A, B, A, B the equipment alternated with the costume.
- **stall_watchdog**: request_snapshot() (a thread of its own; ignored while
  one is written); numbering on after the existing snap_<n>.bin; the
  combination in note_pad and the on-Vita comparison removed (note_pad as
  before test 225).
- **vita_platform.cpp**: the rear touchpad sampled with the front; a new
  touch requests a snapshot.
- Compiled for ARM at -O3 (vita_platform.cpp with -std=gnu++20, as CMake does).
- **Test 226 measured** (D012.zip's log, fast paths on minus off, 0x089B1994):
  the user's battle, 26 pairs: cycles a call +14.1% (t +37.8), instructions
  +14.2%; Replay 17, 16 pairs: +14.8% (t +2.0). Not a gain: slerp_keys copied
  the 128 VFPU registers in and out on every channel. Now in place
  (ctx.vfpu), with compile-time lane tables (vfpu_lanes, vfpu_scalar: the
  run-time lane lambda cost 18% more than the statements on the desktop).
  Equivalence: 0 of 6,000 differ at -O1. Desktop timing, slerp channels,
  whole evaluate_channel: statements 125 ns, native 128 ns.
- **The 4 snapshots** (SELECT-contaminated): 580 bytes; most in double-
  buffered display-list-like records (0x09846xxx and 0x0989Exxx, 16-byte
  stride, a 1/0 flag); pointers 0x08BF.... at 0x08BF5BDE-F7 (A) / 0 (B); one
  index-like byte, 0x08BBDC9C, 9 -> 10 (after 1F 03). Costume and equipment
  not separable from them.

## Test 226 (0x089B1994's slerp hand-written)

- **d012_native_089B1994.hpp**: slerp_keys -- L_089B212C to L_089B21FC on a
  local copy of the 128 VFPU registers (vfpu_vector_lane_index): the keys'
  halves (lwl/lwr as 16-bit loads), vh2f by vfpu_expand_half_bits, vcst, vfim
  (0x3F7F8000), vdot with destination prefix 3 (vfpu_saturate_m1_1), vsub/vadd,
  vcmp lt with S 0x400 / T 0x28010 (apply_vfpu_source_prefix_ct with the known
  prefixes; cc lanes, any, all), vmul, vcmov by cc 3 with S 0xF00E4, vscl,
  vocp (NaN: |source|), the lerp exits (cc 0 clear: q4 + q6; cc 1: q4 - q7),
  asin/sqrt/sin/rcp as the statements write them, the two-lane vdots with
  their zero lanes; prefixes E4/E4/0 and cc written back. Called from the
  statements' L_089B212C (fast paths on, default prefixes), then L_089B21FC.
- **vita/natives/make_evaluate.py** (now in the tree): inserts that hook in
  every extraction; it reproduces the tree's .inc exactly.
- **Verified** (vita/natives/tests/statements_native_test.cpp): test 224's
  statements (fast paths off) against this (on), 6,000 random channels (types
  0-15, 2,251 type 4): 0 differences at -O1; at -O2, 10 channels, 70 values,
  every one a NaN's sign bit only (the statements alone differ between -O1
  and -O2 likewise). Planted faults: 0.6366... in the |dot| < 0.7071 branch, 17
  channels; in the other branch, 26. Units 0107, 0024, 0038 compile for ARM
  at -O3.
- **pmu.cpp**: d012_fast_on flipped every report again ("fast paths").

## Test 225 (memory snapshots for the costume search)

- **Test 224 measured** (log_0d8175, the pre-set paired test, hand-written
  minus generated): the map, 20 pairs: cycles a call -3.6% (t -5.9, a gain),
  instructions -6.2%, data stalls -22.1%; about -0.05 M cycles a frame (0.15%).
  Replay 17, 18 pairs: -6.5% (t -1.1, not a gain). The native still runs the
  generated statements for everything but the loop and single-key channels.
- **stall_watchdog.cpp**: note_pad sees L + R + SELECT pressed; a detached
  thread writes 0x08800000-0x09FFFFFF to ux0:data/D012/snap_<n>.bin; after
  every fourth, compare_last_four logs the bytes equal in snapshots 1 and 3,
  equal in 2 and 4, and different between them (grouped, at most 200 lines).
  Tested on the desktop with constructed snapshots (ASan/UBSan): the costume
  bytes found, a byte changing every time and one changing once left out.
- **pmu.cpp**: no longer flips d012::g_natives_on.

## Test 224 (the native's statements from the current generator; the whole native measured)

- **Test 223 measured** (log_239e03, the map): an evaluated channel 838
  cycles (fast path on) / 883 (off), about 70 a call: about 58,600 of an
  unmeasured call's ~78,000 cycles (the sampled calls, 346,000, were inflated
  by the measuring's system calls). Evaluation instructions 36,500 a call,
  mostly in the ~16 multi-key channels (~2,000 each).
- **d012_native_089B1994_evaluate.inc** extracted again (make_evaluate.py)
  from test 211's generated unit 0107: known VFPU prefixes (test 211), 1,438
  lines (1,984). vita/natives/tests/statements_compare_test.cpp: old and new
  on 6,000 random channels (types 0-15, 0-8 keys of 3-4 values, half and float
  keys, every kind, weights 1/1.5/0.5/0.25/inf/NaN/0/-1, both modes): 0
  differences; a planted fault (0x3F3504F3 -> F4) caught in 2,656. The
  single-key path against the new statements: 0 differences in 20,000.
- The sampling brackets of test 223 removed. pmu.cpp flips d012::g_natives_on
  every report (d012_fast_on stays on); [pmu-fn] says "hand-written on/off".

## Test 223 (where 0x089B1994's time goes)

- **Test 222 measured** (log_a27e78, the pre-set paired test, fast path on
  minus off): the map, 15 pairs: instructions a call -12.1% (t -3.5), cycles
  -5.5% (t -1.8: not a gain by the rule); Replay 17, 16 pairs: -7.7%, -0.9%
  (t -0.1). The generated function's executed guest instructions on the map
  (test 211's count): the channel loop, weights and skip 47.5%, the writes
  into the bone 24.7%, format/type/single key 12.2%, slerp and other types
  6.7%, the key search 5.7%; its callees 0x089B9150 and 0x08935828 about 1%.
  In the native (since test 207) the loop is hand-written; the evaluations
  still run the extracted statements.
- **d012_native_089B1994.hpp**: SampledCall (one call in 16): slot 10 the
  whole call, 11 each evaluate_channel, 12 an empty bracket after each; the
  loop is the whole less the evaluations less twice the empty brackets.

## Test 222 (0x089B1994: the single-key channel hand-written)

- **Test 221 measured** (log1_1, log2_1): the glyph cache read back in both
  sessions (264 and 469 KiB); after the save load no stretch without a frame
  (test 219: 525 ms in sceFontGetCharGlyphImage). Test 220's had written but
  printed nothing when there was no file to read.
- **The channels on the map** (test 211's count): 2,383 a frame pass the loop,
  1,018 are evaluated, all in blend mode 0: 737 single key (type 0, half
  floats), 281 several keys (274 slerp, type 4); kinds 72: 263, 75: 385 (73/74
  never), 76 and up: 370; 979 plain writes, 38 weighted.
- **d012_native_089B1994.hpp**: evaluate_single_key, before the extracted
  statements: the single half-float key (lwl/lwr pairs as 16-bit loads), the
  VFPU's own vfpu_expand_half_bits, the writes by kind (72: bone+80, flags |
  72, slot 1; below 76 but 73/74: bone+96, | 2, slot 2; 76 and up: bone+112,
  bits 2-4 of bone[2] and 5-6 of bone[66] cleared, 32/64 for 77/above, slot
  3, bit 4/8/16), blend mode 0's weight slot and bone[200] (bit << 16 above
  the constant at 0x089D21B0), C000 as vh2f leaves it, s0 = keys. Taken only
  for type 0, half keys, count < 2, weight not below 1, kinds other than 73/74
  and default VFPU prefixes. d012_fast_on (weak; null: on) switches it.
- **Verified**: /tmp's fast_test (the fast path against the extracted
  statements, 20,000 random channels, ASan/UBSan): 9,815 through the path, 0
  differences in memory, VFPU registers and control, s registers; a planted
  fault (flags | 73 for kind 72) caught in 586. Unit 0107 compiles for ARM at
  -O3.
- **pmu.cpp**: the prefetch stays on; d012_fast_on flips every report;
  [pmu-fn] says "fast path on/off".

## Test 221 (the glyph cache written straight, and every outcome logged)

- **Test 220's second session** (log_2e40ea): no "read back" line; the menu
  after the save load 527 ms in sceFontGetCharGlyphImage again. Its code said
  nothing without a file, for an ignored file, or when writing failed, and
  wrote through a .new file and a rename.
- **vita_pgf_font.cpp**: written straight to glyph_cache.bin (fopen "wb";
  a file cut short reads up to the cut); lines for no file yet, read back,
  ignored (another format, another font), written (its size), and failures
  (strerror). Compiled for ARM at -O3.

## Test 220 (the glyph cache kept on the memory card)

- **Test 219 measured** (log_834634): no freeze; Replay 17 and a battle of
  the user's to their ends, no read in place over 100 ms logged. Mispredicted
  branches (test 218's per-function counter 2): about 0.5% of instructions,
  80-97k a frame, at ~10 cycles about 3% of the cycles; 0x0883C2E8's subtree
  46% of them in a battle, in proportion to its cycles (0.9% of its
  instructions against 0.3-0.8% elsewhere): no recompiler change worth it.
  The game core's cycles, all measured: executing ~55-65%, data cache
  14-18%, instruction cache 13-15%, mispredictions ~3%, TLBs <0.1%.
- **vita_pgf_font.cpp**: serialize/load_kept (magic D012GLY1, the cell
  layout, the font's name and file; metrics and glyph images, at most 4
  MiB), read at the font's opening; keep_writing, a detached thread, writes a
  copy every 10 s when the cache was added to (to .new, then renamed).
  Round trip tested on the desktop with ASan/UBSan.

## Test 219 (small reads behind a busy disc reader)

- **Test 218's log** (log_bea13e): at 505 s, near Replay 17's end, 1,507 ms
  without a frame, 100% in sceIoReadAsync; the audio's new line named it (94%
  sceIoReadAsync; 848 + 522 ms of silence). Tests 208-217's logs have no such
  stall. Reads under kBesideBytes (64 KB) were done in place; IsoImage's
  vita_read_lock_ is held across each MiB of the reader thread's reads. The
  renderer change worked: at 400.5 s, 410 ms without a frame with
  ffst_thread waiting in the kernel ("host") and the audio thread writing: no
  "ran dry".
- **hle_io.cpp**: DiscReader::reading (around each job's read);
  disc_reader_busy(); read_beside and read_async_beside do a small read in
  place only when the reader is not busy. sceIoReadAsync logs a read in place
  over 100 ms (its count, the kind of file). Compiled for ARM at -O3.

## Test 218 (mispredictions per function; long renderer waits to the kernel; the audio's gaps named)

- **Test 217 measured** (log_196001, the pre-set paired test, 0x089B1994,
  prefetch on minus off): the map, 57 pairs: cycles a call -1.9% (t -20.1, a
  gain), data-stall cycles a call -20.9%, instructions +3.6%; Replay 17, 26
  pairs: cycles a call +9.7% (t +1.9, not a gain), data stalls -10.0%. The
  prefetch stays. The audio: after each save load a gap of about 100 ms
  (below the [hitch] lines' 250 ms), and 186 ms during a 334 ms
  sceGeListSync (the game thread blocked on the renderer, the audio thread
  ready in a delay).
- **pmu.cpp**: counter 2 is now event 0x10 (mispredicted branches) and
  counter 5 0x60 (instruction-cache stalls): the slots (counters 0-2) give
  mispredictions a call; the frame line unchanged in content.
- **hle_media.cpp**: ge_list_finished (the condition), ge_worker_wait_for;
  sceGeListSync mode 0 waits up to 20 ms, then kernel().wait_host with a poll
  returning the same state.
- **stall_watchdog**: samples every 50 ms into two seconds of history;
  recent_activity(ms) summarizes it; audio_sink's "ran dry" line appends the
  last second's.
- Compiled with the VitaSDK (GCC 15.2.0) for ARM at -O3: no errors or
  warnings in the changed code (hle_media.cpp's frame_start_us warning is
  older).

## Test 217 (back to the list; the next bone prefetched)

- **Test 216 measured** (log_c467cc, the map with four enemies, against test
  215): cycles a frame 33.4 -> 35.0 M (+4.8%), instructions 19.52 -> 19.98 M,
  data-cache stalls 10.1 -> 13.0%, instruction-cache 10.7 -> 13.6%, game
  thread 41.2 -> 42.2 ms. The ARM code of the running functions the same size
  (4.89 MB in tests 214 and 216): the cost is longer live ranges, more spills.
  gen_env.sh back to the list.
- **d012_native_089B1994.hpp**: at each channel, __builtin_prefetch (pld) of
  the next channel's bone (its lines at 0, 32 and 192), when there is a next
  channel and its index is in range, and d012_prefetch_on (weak; null: on)
  is not 0. Unit 0107 compiles at -O3 with it.
- **pmu.cpp**: defines d012_prefetch_on and flips it after each 5-second
  report; [pmu-fn] lines add cycles, data-stall cycles and instructions a
  call, and "prefetch on/off" for the window. The judgement, set before the
  test: neighbouring windows paired, 0x089B1994's cycles a call compared
  (paired t-test), a gain if the mean difference is below zero by more than
  twice its standard error.
- **Checked with the VitaSDK itself** (the user's, GCC 15.2.0, now in the
  sandbox): the plugin, built as vita.cmake does (vita-elf-create, psp2rela,
  vita-make-fself; the stubs with vita-elf-export, vita-libs-gen), failed to
  link with optimization ("undefined reference to memset": GCC made a memset
  of the slots' reset loop, and the plugin has no C library). Its
  CMakeLists.txt adds -ffreestanding -fno-tree-loop-distribute-patterns; it
  now builds without errors or warnings with no optimization, -O2 and -O3,
  with libd012_pmu_stub_weak.a. pmu.cpp (with D012_HAS_PMU, the real
  psp2/vshbridge.h) and unit 0107 (the native with its prefetch: three pld)
  compile for ARM at -O3.

## Test 216 (every function whole in locals, measured with the counters)

- **Test 215's per-function counters** (log_eefbea): the animation functions
  stall on the data cache for a quarter to a third of their cycles (map:
  0x089B1994 26.6%, 0x089B2DE8 23.9%; Replay 17: 36.5%, 30.4%), but are 4-8%
  of the frame: about 1.5-2% of all cycles. Elsewhere 4-19% in every function
  measured (0x0883C2E8, about ten calls a frame: 34.5% of the map's cycles,
  12.7% data stalls): the data waiting is spread out. 0x08867FEC's figures (50-
  320 calls a frame) are mostly the measurement's own system calls.
- **vita/perf/gen_env.sh**: PSPRECOMP_FUNCTION_LOCALS defaults to @all (the
  list before it kept, commented). Generated, inline_leaves, apply_hot_natives
  (4), apply_hot_layout (2,028), apply_pmu_bracket (7): all 113 units compile;
  difftest at -O3 (as built), full comparison, against the list: units 0103
  (162 functions) and 0107 (73) identical, chain and no-chain. Machine code at
  -O3: unit 0103 262,037 -> 286,576 bytes (+9.4%), 0107 303,255 -> 314,418
  (+3.7%).

## Test 215 (the counters per function)

- **Test 213's layout measured** (test 214's log and ELF): the 2,028 hot
  functions in one contiguous 4.9 MB block, no other code inside; the map's
  instruction-cache stalls 14.7% (test 212: 14.2%), game thread 38.6 ms (test
  212: 39.2, test 211: 38.8): within the variation between sessions. The
  instruction cache misses on the running code's size (1.6 MB), not its
  scattering. The layout stays (the user).
- **d012_pmu.skprx**: commands 3 (begin a slot: the cycle counter and events
  0-2), 4 (end it: the deltas added in 64 bits, a call counted), 5 (a
  slot's total, low or high word, or its calls), 6 (reset all); 16 slots.
- **vita/pmu_functions.txt, vita/apply_pmu_bracket.py** (after
  apply_hot_layout.py): a listed function's body becomes
  recomp_unit_N_measured, behind a wrapper of the old name calling
  d012_pmu_begin/d012_pmu_end (weak in the generated code; defined in
  host/bench/pmu.cpp). 0x08841604 is a second entry of recomp_unit_1007, not
  a function start: not wrapped. Unit 0107 compiles at -O3 with it.
- **pmu.cpp**: a [pmu-fn] line per measured function every 5 s (calls a
  frame, share of the frame's cycles including callees, IPC, data and
  instruction cache stalls of its own cycles); the slots reset after each.

## Test 214 (the gateway's picture: repeated draws counted)

Made on test 213.

- **What the user saw** (a screenshot): the inside of a gateway's arch on the
  world map without its picture.
- **The cause** (gxm_renderer.cpp): test 195 had the screen's drawn-since-the-
  last-copy area grow by what each draw writes; repeat_draw never adds to it
  (off-screen buffers' area has had the same gap since test 143). A draw
  reading the screen after repeated draws on it could take the last copy,
  without them.
- **The screen as before test 195**: its area grows by the whole screen with
  each draw; its reads give no area. Test 196 (the picture shown read as it is)
  stays.
- **Repeated draws counted** (repeat_draw): the area grows by the draw's
  scissor (the whole screen, for the screen) when the buffer was copied this
  frame.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK headers
  with no new errors or warnings; the host tests; the format check. Not built
  with VitaSDK, not run.

## Test 213 (the code that runs, placed together)

- **Test 212's counters** (log_56fb1b; d012_pmu.skprx found, the game core
  0): the map with four enemies 18.2 million instructions a frame, stalled on
  the data cache 13.9% of cycles, the instruction cache 14.2%, the TLBs 0.04%;
  Replay 17 16.0 million, 18.1%, 14.3%, 0.05%. 97k and 80k branches
  mispredicted a frame. The cycle counter shows about 33 million cycles a map
  frame, twice what 444 MHz gives in a 39 ms frame: its rate is not yet
  understood (the shares, all in the same cycles, stand).
- **The footprint** (test 211's map count, test 211's machine code): 976
  functions run, 2.71 MB; about 1.64 MB of their code executes (1.84 MB of
  32-byte lines), out of 13.0 MB of generated game code. More than the L2
  cache (512 KB): ordering cannot make it fit, but can make it dense.
- **vita/hot_functions.txt**: the 2,028 main-program functions with any
  block run in tests 210's and 211's seven counts, by guest address.
- **vita/apply_hot_layout.py** (after apply_hot_natives.py in
  regenerate.sh, and among its inputs): `[[gnu::hot]]` on its own line before
  each such function's definition (tools matching '^void recomp_unit_N_entry('
  still match). Unit 0103 compiled at -O2: all 162 hot functions' bodies in
  .text.hot, their 26 split-off cold parts (`.cold`) in .text.unlikely.

## Test 212 (the performance counters, through a kernel plugin done properly)

- **Test 211 measured** (test 210's counts priced with test 211's machine
  code): the map 15.15 -> 14.34 million ARM instructions a frame (-5.3%),
  battle 17.84 -> 16.17 (-9.4%); the prefixes' decoding went, their lane work
  stays. Frame time: about -0.5 ms on the map (counting builds 673 -> 690
  frames in 30 s): instructions cut give about a quarter of their share in
  time, so the open question is what the core waits on.
- **port-src/port/vita/pmu_plugin**: d012_pmu.skprx exports one system call,
  d012PmuControl (library D012Pmu), everything in registers: command 1
  selects six events (bytes of the second and third arguments), resets and
  starts the counters (PMSELR, PMXEVTYPER, PMCR E|P|C, PMCNTENSET); command 2
  returns one value (an event counter, PMCCNTR, or the core from MPIDR). No
  user memory touched, so no copy functions (renamed between VitaSDK
  versions: the first build of this test failed on them) and no kernel
  library linked; ENTER_SYSCALL/EXIT_SYSCALL used where the SDK defines them.
  Tests 100-106's plugin set PMUSERENR from threads of its own and the bit
  never reached the game's thread; test 104's ScePamgr route crashed (no such
  import on retail).
- **build.sh** builds it before the game (vita_create_stubs: the weak stub
  libD012Pmu_stub_weak.a into build/vita_libs); **vita.cmake** links it and
  SceVshBridge only when that stub exists, and compiles host/bench/pmu.cpp,
  only, with D012_HAS_PMU.
- **host/bench/pmu.cpp**: at the first flip, _vshKernelSearchModuleByName
  ("d012_pmu") before any call (a weak import left unresolved would jump to
  0); events 0x68 instructions, 0x61 data cache stall cycles, 0x60
  instruction cache stall cycles, 0x83 and 0x82 data and instruction main
  TLB miss stall cycles, 0x10 branches mispredicted; read once a frame at
  sceDisplaySetFrameBuf on the game thread (eight calls; the core read
  before and after, a frame with a move in between not counted); a thread
  moved to another core starts over there; a [pmu] line every 5 s.
- **build.sh** prints the plugin log's error lines when it does not build.
- **The first run** (log_75bc1f): the plugin found and counting (start-up:
  IPC 0.61-0.64, data cache stalls 5-18% of cycles, TLB 0.1-0.2%), but the
  log ends mid-line at 17.7 s, after the cycle counter's first wrap (~9.7 s
  after the start at 4.6 s). The plugin now turns the counters' overflow
  interrupts off (PMINTENCLR) and clears pending overflows (PMOVSR) when it
  starts them.

## Test 211 (VFPU prefixes known at generation time)

- **Test 210's counting build** (vita/perf/count_blocks.py, block_table.txt
  and four counts: the map, three battles), attributed per ARM instruction
  with test 208's line tables over the whole main program (90,470 blocks):
  the map 15.2 million ARM instructions a frame in the game code (1.5 million
  guest instructions): VFPU/FPU helpers 31.8% (battle 36.1%), guest memory
  14.8% (aot_host 46% of it), labels and local dispatch 10.0% (the entry
  `switch (entry_id)` 75% of it), registers to and from the context 8.8%,
  calls 5.6%. Within the helpers: apply_vfpu_source_prefix_ct 32.5%, the
  destination prefix and its saturations 21%, eat_vfpu_prefixes 3.1%: the
  prefixes, decoded lane by lane at run time, about 18% of all.
- **allegrex_context.hpp**: `kRuntimePrefix`, `vfpu_prefix_k`,
  `vfpu_prefixes_default_k`; apply_vfpu_source_prefix_ct,
  read_vfpu_vector_with_source_prefix_ct and
  write_vfpu_vector_with_destination_prefix_ct take a `Known` prefix, and
  execute_vfpu_vdot_ct, vscl_ct and vcmov_ct `SPrefix`, `TPrefix`, `DPrefix`
  (defaulting to kRuntimePrefix: read vfpu_ctrl as before; one body for both;
  vscl's T prefix with its swizzle cleared becomes a constant).
- **codegen_main.cpp** (lower_known_vfpu_prefixes): with a prefix known and
  trusted, the known value appended (decimal; the tagging pass accepts both
  argument counts). `VfpuPrefixState::trusted`: set by a literal prefix write
  or a consuming operation; not by the block-start assumption (a caller can
  leave a prefix pending at a call: the fuzz test, vita+inline, g015's first
  vcmov); cleared by an instruction the interpreter runs
  (execute_extra_instruction, which the early return used to skip: the fuzz
  test's f002, a known S prefix applied after an interpreted vrnds had
  consumed it). With trust cleared, the values themselves stay, so the old
  lowerings are unchanged (with PSPRECOMP_NO_KNOWN_VFPU_PREFIXES the generated
  code is byte for byte test 210's). PSPRECOMP_NO_KNOWN_VFPU_PREFIXES turns the
  new lowering off.
- **Checked**: the helpers, 200 random prefix combinations x 20 states, known
  against run time, both with and without PSPRECOMP_VFPU_NO_FAST_PATHS:
  identical but for two NaN products of the other sign (both operands NaN:
  which one survives is the compiler's operand order). The game code: 3,410
  known values, each backed by the write or consuming operation before it in
  its block; all 113 units compile. VFPU fuzz test (--nan-canonical): vita+host
  seeds 1-3 equal to test 210's (f011 f015 f019; all match; f007 f019 f038),
  vita+inline seed 1 equal (f011 f019); vita seed 1 adds f015, the same values
  as vita+host's f015 in test 210 (a prefix pending across g015's return, which
  the old block-start assumption at the return label does not carry: test
  210's). Difftest, full comparison, test 210's code and header against these,
  chain and no-chain: unit 0107 0 of 73, unit 0104 (the most known prefixes) 0
  of 91.
- Known, not this change's: the fuzz test with NaNs compared bit for bit fails
  32 of 60 (vita) already in test 210's tree (payloads and signs only).

## Test 210 (the save list read beside the game)

- **Test 209 measured** ([audio] ran dry): Replay 17's start 290 ms of
  silence (139 + 151; test 208: 1,080), the first menu track 1,022 ms (708 +
  314; 1,138): the delay wake-up works where the stalls are game code spread
  over calls, not inside one system call or one loop. The rest: the battle
  replay menu's stall, 376 ms, 100% in sceUtilitySavedataInitStart (the save
  list of the replays, read on the game's thread: request_slots); at start-up
  1,961 ms, 55% in one place of game code (0x08933328: a loop, no check points).
- **The save list beside the game** (hle_savedata.cpp: `SlotLoad`,
  start_asking starts the read on a worker and returns, present_asking shows
  the list or answers it at the first asking_poll -- Update or GetStatus --
  after the read; a new request, a closed dialog or a request of another kind
  waits for a read still running). The dialog stays INIT then VISIBLE while
  the list is read, as for the PSP's utility. request_slots reads only guest
  memory the game leaves alone while the dialog is up, the memory card's path
  and files: as the load and save worker already did.
  <prefix>_SAVEDATA_ON_GAME_THREAD reads it in place, as before.

## Test 209 (the kernel's clock up to real time at check points; natives off)

- **Test 208 measured.** The hand-written 0x089B1994: per call (its [hot]
  time over its [calls]) about 213-222 us on the map with it on against 228
  off, 84 against 85 in Replay 17 (the reviewer): a few percent of the
  function at most, 0.1-0.2 ms a frame, under the 1-4 ms between sessions;
  the game thread's total does not show it (paired by the second, the
  difference moves with a one-second shift of the alignment: +0.02 to +0.50
  ms). The lowest second of Replay 17 (16.7 fps both ways) is the renderer's:
  game thread 32-33 ms, rendering 23-27 ms.
- **The music's stutter** ([audio] ran dry, test 206): 685 and 453 ms of
  silence at the first menu (a 2.06 s stall: 52% game code at 0x08933328),
  464, 360, 221 ms at Replay 17's start (stalls of 776, 624, 429 ms). The
  kernel's clock is its own: it jumps to the next timer when every thread
  waits (pacing then waits for real time), and in a busy stretch it advanced
  1 ms per starvation boundary (every 20,000 dispatches) or after 100 ms of
  busy time; the game's audio thread, waiting on short delays, was woken that
  late. sceKernelDcacheWritebackAll (20-33% of those stalls in [hitch]) is a
  no-op: the share was other threads running at its return.
- **Kernel::on_starvation**: a thread waiting in a delay (WaitType::Delay)
  whose deadline has passed in real time (`paced_time_now`: the kernel time
  matching real time now, while pacing runs and not loading fast) is made
  ready, then the existing preemption gives it the core if its priority is at
  least the current thread's. The clock is not moved: moving it to real time
  (this test's first form, before the user's build) would have delivered
  extra vblanks in slow frames (process_timers), which the game can see.
- **"Hand-written functions" off by default** (d012_camera.cpp; the natives
  header's weak default); vita/natives/tests switch them on to test them.

## Test 208 (0x089B1994's hand-over completed and tested)

- **The reviewer on test 207**: when a call does not come back, the generated
  code resumes at the call's return label from what is in ctx; before
  0x089B9150 the native wrote s1, s5, fp, the frame, the loop's slots and
  f23-f25, not s0, s2, s4, s6, s7 (the evaluation's carried scratch) nor s3;
  and the difftest never exercised that path.
- **The hand-over** (d012_native_089B1994.hpp): before 0x089B9150 every s
  register as the guest has it (s0, s2, s4, s6, s7 from the loop's carried
  values, s3 the bone); before 0x08935828 also fp = the object and f24 = the
  default weight (the prologue's addu fp, a0 and mov.s f24, f13), which the
  generated code reads from 0x089B24E0 on.
- **difftest --fail-call A**: side B's first call through the runtime to A
  fails; the harness then dispatches as the runtime does (the call answered,
  or run in chain mode, then the generated code resumed at the return label)
  until control is back at the caller, compared to the end. Without the fix it
  caught the missing fp/f24 (seed 1, trial 82: A made too many calls, B
  returned); a copy without sp+8 written was caught (B never finished); the
  missing s registers were not: every path after 0x089B1F28 writes s0, s2, s4,
  s6, s7 before reading them (kept anyway: the hand-over is complete).
- **Base plus offset** (Guest's accessors): the guest masks the base register
  into the RAM window and adds the offset after; the native masked the sum, so
  a pointer at the window's top ran into the guard zone in the generated code
  and wrapped to 0x08000000 in the native (seed 2, trial 144, found by the
  traces: 41,258 identical events, one different store address).
- The header's comment: the evaluation uses the VFPU registers, hi and lo as
  scratch (callers cannot rely on them); it does not leave them untouched.
- Checked (--abi --call-args 089B9150=3 --call-args 08935828=3, --max-calls
  5000): no-chain seeds 1-3, 200 trials each; --fail-call 089B9150 and
  08935828, seeds 1-2, 100 each; chain mode, 60 each of the three: identical.

## Test 207 (0x089B1994 rewritten by hand)

- **What it is** (vita/natives/d012_native_089B1994.hpp, ..._evaluate.inc;
  the analysis in the outputs' rewrite-089B1994/notes.md): the animation
  evaluator. Advances the clip's time (state[16..28]; past the end of a
  looping clip the channel cursors are cleared through 0x08935828 and the time
  goes back to the start); for each 16-byte channel record finds the bone
  (object[12] + index * 256), the blend weight (the argument f13 -- the
  prologue's mov.s f24, f13 -- or the bone's slot weights at 200/204+ by the
  target kind and blend mode), skips weight 0, calls 0x089B9150 for channels
  of the other kind, else evaluates the keys at the time and blends into the
  bone.
- **The native** (d012::native_089B1994, given the runtime): the entry, the
  time, the exits (v0/v1 as the guest leaves them), the loop, bones and
  weights by hand, everything in C++ locals; each channel's evaluation
  (L_089B1BD0 to the loop's continuation, 102 blocks) the generated code's own
  statements, extracted by make_evaluate.py (stack slots as locals, the FPU
  condition a local). Before a call: the guest's frame, loop slots and s
  registers as the generated code expects at the return label, so a thread
  switch inside the callee resumes in the generated code; the registers the
  evaluation reuses (s0, s2, s4, s6, s7) carry from channel to channel.
- **apply_hot_natives.py**: 0x089B1994 -> d012::native_089B1994 (with the
  runtime; it counts its own calls for [calls]); hooks no longer listed are
  removed (the counter's would have counted twice); every vita/natives file
  is copied beside the generated code.
- **The difftest** (tools/difftest): --abi (what callers and callees see:
  at the return v0, v1, s0-s7, gp, sp, fp, pc, f20-f31; at calls a0-a3,
  f12-f19, sp, ra, gp; RAM but the 64 KiB below the entry sp), --call-args
  A=N (the callee reads a0..a(N-1); its answer uses only those), the entry
  arguments in a failing trial's report; build.sh stubs the port's
  psprecomp_native_* helpers.
- **Checked**: 0x089B1994 --abi --call-args 089B9150=3 --call-args
  08935828=3 against the generated code: seeds 1-5, 200 trials each without
  chaining, seeds 1-5 (800 trials) in chain mode, identical (runs stopped by
  the 200-call limit compared mid-run: with --max-calls 5000 identical);
  faults in the hand-written part (kind 72's slot mask) and in the extracted
  part (the kind-72 compare) caught; unit 0107's 73 functions identical.
  Found and fixed on the way: the default weight is f13; a channel that calls
  0x089B9150 must not also be evaluated; f12 at the cursor-clearing call.

## Test 206 (where the music stutters; test 204's copies out)

- **Test 205 measured**: the local context copies (0x089B1994, 0x089B2DE8)
  gain nothing: the map with four enemies, the same activity, 39.7 ms a frame
  on the game thread with "Hand-written functions" on against 39.4 off; Replay
  17 played through twice, 36.5 against 36.4; the two functions' [hot] shares
  unchanged (10.0/9.9% and 5.0/5.5% on the map). The two older natives show
  nothing either (test 203's 1.5 ms was variation). `LOCAL_CONTEXT = []`.
  With waiting counted correctly (test 197), 0x089B1994 is 10% of the game
  thread on the map with four enemies (about 3.9 ms), 0x089B2DE8 5%.
- **The music stutter at the start of tracks** (always there, the user):
  every build since test 191 shows the game waiting for ATRAC's decoding
  ahead at a menu track's start (the second report: 42-66 ms a second), but
  the stutter predates test 191, so that is not all of it. The audio output
  counts frames played that were never written (`window_silent`), but only
  reported them with audio tracing on: now a second with such frames while
  the game was writing says so (`[audio] ran dry`, audio_sink.cpp).

## Test 205 (the local context copies: checked, guarded)

- **The reviewer on test 204**: only invoke_function_direct,
  invoke_chained_call and unlabelled_entry with ctx first were wrapped; any
  other use of the context in a copy (an import with ctx last, an extra
  instruction, a native) would get the local copy; nothing wrote the copy back
  if an exception left the function; the copying cost was not checked.
- **The check** (apply_hot_natives.py, local_copy): after wrapping, any
  `ctx` passed as an argument (`ctx,` `ctx)` `&ctx`) other than to
  rt.invoke_leaf_inline (pure generated code) stops the script, naming the
  line. Today's copies have none; an injected `rt.invoke_import_cached(...,
  ctx)` stops it (exit 1).
- **The guard** (`write_back`, its destructor writes the copy back when
  armed), replacing the text replacement of every return; each wrapped call
  disarms it while the real context is current and re-arms it after reading
  back.
- **The cost** (test 203's [calls]): 0x089B1994 12-22 calls a frame,
  0x089B2DE8 16-43; at most about 650 copies of 848 bytes a frame with every
  inner call taken once.
- Checked: difftest of unit 0107 against the generated code, -O0, 0 of 73
  differ (chain, no-chain); 0x089B1994 and 0x089B2DE8, 60 trials each,
  identical; a fault in the guarded copy caught at return.
- The disc reader (the reviewer, test 201): the disc image is a plain .iso
  (test 203's log), no decompression on the reader: 0x58 stays.

## Test 204 (0x089B1994 and 0x089B2DE8 with a local copy of the context)

- **Test 203 measured** ("Hand-written functions", 0x0889DC30 and 0x08867FEC):
  Replay 17 played through twice, on 34.7 ms a frame on the game thread
  (median 27.0 fps), off 36.2 ms (26.6); the map with four enemies, the same
  activity, 39.0 against 39.1 ms.
- **The local-context copies** (vita/apply_hot_natives.py: `LOCAL_CONTEXT`,
  `local_copy`, `add_local_context`): the entry function of each listed
  function is copied as `<name>_local`, in which `ctx` is a local
  AllegrexContext (848 bytes) copied from the caller's; every runtime call
  that takes the context (invoke_function_direct, invoke_chained_call,
  unlabelled_entry) writes the copy back first and reads it back after, and
  every return writes it back. The entry function runs the copy when entered
  at its start with `d012::g_natives_on` (after the call counter's hook).
  Why: the generated code reaches the context through a reference while game
  memory is written through byte pointers, so the compiler reloads the VFPU
  registers, the FPU condition and the rest after every guest store; nothing
  can reach the local copy. The function's own time on the map (test 110's
  line tables): 48% guest memory, 20% VFPU and FPU helpers.
- **Checked** (difftest, unit 0107 as generated against with the copies, -O0):
  0 of 73 functions differ in chain and no-chain mode; 0x089B1994 and
  0x089B2DE8 alone, 60 trials each, identical. A deliberate fault in either
  copy only (the stack frame 4 bytes off) is caught at once (at return, and
  at the first call), so the harness runs the copies.
- vita/natives/d012_hot_natives.hpp: `g_natives_on` has a weak default (the
  difftest, the tests); the port's definition wins.

## Test 203 (the hand-written functions' switch; the hook can pass the runtime)

- **Test 202 measured, by replay** (the logs name each replay's save):
  Replay 17 with "Jump tables called directly" on (test 201, 217 s) 32.7 ms a
  frame on the game thread, median 28.7 fps, 10% 23.5; off in the same
  session 37.1 ms, 26.6, 21.7; off in tests 200 and 202: 38.6 and 35.0 ms.
  Replay 19 (render-bound, 10-11 ms of rendering): 26.4 against 26.2 ms. The
  map with four enemies, the same activity, in one session (test 202): 39.0 ms
  on, 38.5 off. Since test 200 the map is about 3 ms faster with the switch
  off too: the disc reader's priority (test 201).
- **"Hand-written functions"** (vita/natives/d012_hot_natives.hpp:
  `d012::g_natives_on`, checked first by each native, which then declines;
  port-src/port/host/d012_camera.cpp: its definition and the Engine setting
  `engine.natives`). The call counters ignore it.
- **apply_hot_natives.py**: `NATIVES_WITH_RUNTIME`, natives called as
  name(rt, ctx, aot_mem_shared) (for 0x089B1994, which calls 0x089B9150).
- **vita/natives/tests/native_tests.cpp**: the reference wrappers declare
  aot_ram (host addressing, test 106; the test no longer compiled), and define
  the switch. 0x08867FEC: 200,138 cases, 0 differ.

## Test 202 (jump tables called directly, on by default)

- **Test 201 measured, the switch off and on in one session**: a battle 37.1
  ms a frame on the game thread off (179 s), 32.7 on (218 s), the same calls
  of the animation pair; the map with four enemies 38.9 ms on, against test
  200's 41.6 (switch off, 400 s of the same activity); an effect-heavy battle
  render-bound (10-11 ms rendering) and unchanged.
- **The difftest over every unit with a recognised jump table** (37 units;
  side A the same generated code with `rt.tail_chain_on()` replaced by false,
  side B as generated, -O0, chain and no-chain): units 0013, 0014, 0016, 0033,
  0034, 0035, 0049, 0055, 0056, 0064, 0065, 0071, 0074, 0076, 0077, 0078, 0081,
  0082, 0084, 0099, 0102, 0108, 0109 identical; 0003, 0009, 0010, 0030, 0032,
  0042, 0066, 0070, 0080, 0091, 0095, 0103, 0105, 0110 differing only by one
  more call in 17 functions, each with a recognised table or calling one
  (0x08982070, 0x089805B4, 0x08983FB8 through 0x089A0384 to 0x089A12FC and
  others: B calls the case 0x088507E8 and returns to its caller, A leaves it to
  the dispatcher). 0x08980648 (unit 0095, no table) differs against itself
  too. The 77 recognised jr: none loads its target through sp.
- **On by default** (runtime.cpp: PSPRECOMP_NO_TAIL_CHAIN turns it off; the
  Engine setting is saved again).
- tools/difftest/build.sh: the port's native helpers (psprecomp_native_*, C
  names) the harness lacks become functions that do nothing, so units that
  call them (unit 0076: psprecomp_native_fill_bytes) link and compare.

## Test 201 (the disc-reading thread above the audio threads)

- **Test 200 measured**: -O3 clearly faster than -Os (the user, both builds
  side by side): code size is not what the game thread waits on (the
  reviewer's step 4); -O3 stays. Its -O3 log: leaving story mode to the
  replay menu, after the autosave, disc reads at about 1 MB/s (1519 KiB in
  1434 ms, 848 in 804, 932 in 943; test 111 read the 1519 KiB in 171 ms),
  pauses of 1.6 and 2.3 s. Slow large reads also in test 193 and test 200's
  -Os log; not in test 111.
- **The disc-reading thread at priority 0x58** (hle_io.cpp,
  disc_reader_main): above the SAS mixer (0x60) and ATRAC's decoding ahead
  (0x61, raised since test 191) on the system core; at the default it got
  only what they left when the music changed.

## Test 200 (direct calls only for recognised jump tables; off by default)

- **The reviewer's finding**: test 199 took any jump whose target was not the
  current $ra for a jump; a return through another register (`move t0, ra;
  jal helper; ... jr t0`) has $ra pointing inside the function, so it would
  have been called as a nested call again (test 198's bug), and the difftest
  of 3 units of 113 could not rule that out. The reviewer's other point: the
  dispatcher's cost was small anyway (test 193: 317-352 entries a frame, about
  0.1 ms; the 21% of samples were time in functions it entered, so the "up to
  6 ms" estimate was wrong).
- **Only recognised jump tables** (codegen_main.cpp: `is_jump_table_jr`, a
  jr rs (not $ra) whose previous instruction is `lw rs`, with an sltiu/sltu
  bounds check and a lui within the 15 instructions before; the flag
  `table_jump`): at such a jr, the exit for a target outside the function
  calls it directly; the dispatch table's default arm does so only with
  `table_jump`, and never to the current $ra. 77 jr recognised, 18,991 not.
- **Off by default** (runtime.cpp: on with PSPRECOMP_TAIL_CHAIN; the Engine
  setting "Jump tables called directly" not saved, off at every start) until
  the difftest has run over every unit in chain mode.
- **-Os can be built** (the reviewer's step 4): PortableKit/CMakeLists.txt
  accepts `s` as well as 0-3 for PSPRECOMP_GENERATED_OPT_LEVEL (the compile
  option is `-O${level}`), and the start-up line prints the level as text
  ("Game code compiled at -Os"). For an -Os build the .bat passes
  GENERATED_OPT=s instead of 3.
- Checked: all 113 units compile; the difftest against test 196's code (direct
  calls on in the harness), both modes: unit 0102 0 of 65, unit 0107 0 of 73,
  unit 0103 1 of 162 (0x089A12FC, its one direct call to the case it jumps to).

## Test 199 (test 198's direct calls only for jumps, not returns)

- **Test 198 broke battles**: character models missing, slower; its log's
  [dispatch] returns rose from 48% to 70%. The dispatch table's default arm,
  where test 198 put the direct call, is also how a function returns to a
  caller outside itself (jr $ra, the address not in the function): the
  caller's rest then ran as a nested call instead of being returned to. The
  interpreter tests did not catch it (their programs do not return into other
  generated functions); the difftest, not run for test 198, does: test 198's
  unit 0102 against test 196's, chain mode, functions that make no calls made
  one (0x0899C1C0, 0x0899C1D4, 0x0899C24C...).
- **Only jumps** (codegen_main.cpp): `if (rt.tail_chain_on() && local_pc !=
  ctx.gpr[31]) (void)rt.invoke_chained_call(ctx, &aot_mem_shared);` -- a
  target equal to $ra is a return and returns as before.
- Checked (difftest, test 196's code against test 199's, -O0): unit 0102 0 of
  65 differ (both modes), unit 0107 0 of 73 (chain mode), unit 0103 1 of 162:
  0x089A12FC, the jump table, making its one call to the case it jumps to
  instead of leaving it to the dispatcher. All units compile.

## Test 198 (the reviewer's step 2: jumps that leave their function, called directly)

- **What sent the code through the dispatcher** (test 194's [dispatch] lines,
  battle: median 610 entries a frame, 48% returns): 0x0899FE0C 237 and
  0x0899FE58 235 a frame (the return addresses in 0x0899FDC4's 22-bit loop
  after its calls to 0x089A12FC), 0x089A040C 103, 0x089A03B4 97, the case code
  0x089A13E4-0x089A1438 (38-60 each). 0x089A12FC is a 22-way switch (sltiu,
  a table at 0x089D18F4, jr); its cases lie outside the function as the
  generator divides the code, so the jr left the unit: the generated code set
  ctx.pc and returned to the dispatcher, breaking the callers' native chain,
  and their returns came through the dispatcher too.
- **A jump that leaves its unit is a tail call** (codegen_main.cpp, both
  dispatch tables' default arm: after `ctx.pc = local_pc`, `if
  (rt.tail_chain_on()) (void)rt.invoke_chained_call(ctx, &aot_mem_shared);`
  then return as before). The target runs through the runtime's table and ends
  returning to the caller (ctx.pc = $ra), as from the dispatcher; over the
  depth limit, at an address with no function, or off, the dispatcher takes
  it as before. In every function (8,862).
- **The switch** `CorpusProcessState::tail_chain_off` (corpus_abi.hpp;
  `CorpusRuntime::tail_chain_on`; `Runtime::tail_chain`/`set_tail_chain`;
  `PSPRECOMP_NO_TAIL_CHAIN`), in Engine settings as "Jump tables called
  directly" (`engine.tail_chain`), for the reviewer's off-and-on comparison in
  one session.
- Checked: all 113 units compile; the interpreter tests (block,
  vita-function, vita-inline, vita-host+hooks) pass with the generator.

## Test 197 (the game thread's waiting measured)

- **Test 194, heavy battle moments** (game thread over 45 ms a frame, [hot]):
  "waiting" 16.9%, sceGeListSync 6.4% (2.7% in normal battle), audio output
  3.7% (1.3%), 0x089B1994 5.3% (4.6%): about 30% of the thread not game code.
- **"Waiting" only while nothing runs** (stall_watchdog.cpp): until now a
  sample was "waiting" for 8 ms after each idle stretch (game code then counted
  as waiting), and a thread blocked in a system call (audio output's pacing
  delay, a GPU sync) left the call active while nothing ran, so the idle time
  was counted as that call. Now `idle_now`, set while Kernel::schedule has
  nothing to run, comes first.
- **The [idle] line** (kernel.cpp: Kernel::schedule times each stretch with
  nothing to run, `Thread::last_wait` keeps what a thread waited for before
  make_ready clears it; stall_watchdog: `idle_ended`): ms a frame with nothing
  to run, by what ended it: an interrupt, or the wait of the thread made
  ready (vblank, host, delay, sema, eventflag...).

## Test 196 (the swirls: the picture shown read as it is)

Made on test 195.

- **What test 195 showed** (the user: no change): the swirl 50.7-55.9 s at 11.1-
  11.3 fps, waiting on the renderer 71 ms a frame. Its draws (the slow
  frames' dump): about 17 a frame of a 62-vertex mesh into one display buffer
  (0x04044000 or 0x04000000) with the other as its texture: the new frame
  drawn from the picture shown, never from itself.
- **The cause** (gxm_renderer.cpp, source_for): a read of the picture shown
  (display_base[s.front]) came back as which -1, the screen being drawn; a
  draw on the screen reading it was taken for one reading the buffer it draws
  into (read_from.which == want): a copy and a split for nearly each piece.
- **The picture shown is which -4**: read as it is (its memory), with no copy.
  EX Revenge's pass accepts it as before (-1 or -4); a block transfer takes it
  for the screen as before.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK headers
  with no new errors or warnings; every use of a read's source checked; the
  host tests; the format check. Not built with VitaSDK, not run.

## Test 195 (the screen's copies; the GPU profile on the status screen)

Made on test 194.

- **What test 194 showed** (the user: the swirls entering a gateway and
  starting a battle slow): 73.5-78.8 and 98.2-103.5 s at 11.1-11.4 fps, the
  game's code 17-25 ms a frame, waiting on the renderer 64-72 ms; the drawing
  thread 63-70 ms a frame, the GPU busy 51-70 ms; 16.19 copies of a buffer
  drawn into itself a frame, the screen's scenes 16.70-29.02 a frame (most
  38), copies 15.9-29.8 ms of GPU. No earlier log holds a swirl to compare.
- **The screen's copies** (gxm_renderer.cpp, submit_draw, feedback_copy): what
  a draw writes (a 2D draw's vertices, else its scissor) worked out for the
  screen too, and the screen's dirty area grows by it (it grew by the whole
  screen); a 2D draw reading the screen gives its texture coordinates' area,
  so it reads the last copy when that area was not drawn on since. A read
  without a copy ("direct") stays off-screen only. A line every 5 seconds:
  copies and reuses a frame.
- **The status screen's test line** (vita_platform.cpp): "GPU profile, about
  N s left" while it records (gpu_profile_until_us, set each frame); the GPU
  profile was never one of the timed tests that line shows.
- Checked: the changed files compile for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format check.
  Not built with VitaSDK, not run.

## Test 194 (ATRAC's decoding ahead below the SAS mixer)

- **Tests 190-193 measured, battle-overlay time only** ([hle-time], game
  thread, median a frame): SAS mixing (__sceSasCoreWithMix) 0.96 ms (test
  190), 4.33 (191), 3.27 (192), 5.00 (193); ATRAC (sceAtracDecodeData) 1.75,
  0.14, 0.14, 0.15. Test 191 put the ATRAC decoding-ahead thread at priority
  0x50, above the SAS mixer's 0x60 on the system core: ATRAC was fixed, and
  the mixing ahead came late, the game waiting for it, about 2.5 ms a frame
  worse together. Test 193 also: on the map the game waited 0.00 ms a second
  for decoding ahead (only sceAtracDecodeData waited, in the menus); the log
  says "Game code compiled at -O3".
- **The decoding-ahead thread at 0x61** (hle_atrac.cpp): just below the mixer,
  above the default (test 190's, where decoding ahead was often late).

## Test 193 (sceAtracAddStreamData without waiting; the level in the log)

- **A correction about test 192:** it was not built at -Os.
  update-d012-build-lines.bat passes GENERATED_OPT=3, which overrides
  build.sh's default (and this CMake accepts 0-3 only), so tests 191-193 are
  all -O3. Test 192 against test 191, the same settings in two sessions: the
  map with four enemies 45.5 ms a frame on the game thread (41.8), with three
  38.9 (38.1), a battle with assists 41.1 (39.0): the same scene varies by up
  to about 4 ms between sessions. -Os is untested. Now the log says the level
  at start (vita.cmake: `D012_GENERATED_OPT_LEVEL` on vita_platform.cpp alone;
  "Game code compiled at -O3"). The dispatcher: 317-352
  entries a frame, 54% returns to $ra, the most entered 10-19 a frame each:
  about 0.1 ms; nothing to win. ATRAC: 145-244 frames in 5 s decoded ahead,
  0-2 on the game thread, the game waiting 6.3-45 ms a second for decoding
  ahead (test 191: 13.5-42).
- **sceAtracAddStreamData no longer waits for a frame being decoded**
  (`needs_decoder`): its store_added writes the stream buffer's fields
  (stored, written, cursor, wraps), which the worker does not touch while it
  decodes (it copies its frame's bytes before releasing the lock), and reads
  ahead_frame and next_frame under the lock, where the worker changes them.
  The game calls it right after each frame it decodes, while the next one is
  decoding. The [atrac] line names the call that waited longest.

## Test 192 (game thread: ATRAC's waits, the dispatcher counted, -Os)

- **Test 191 measured** (four scenes): 0x089B1994 and 0x089B2DE8 together
  3.2 ms a frame on the map with four enemies, 3.0 with three, 2.0 in a battle
  with many assists, 1.5 with none; the fourth enemy cost about 4 ms of game
  thread (38.1 -> 41.8 ms), of which these two 0.2; assists about 7 ms (31.8 ->
  39.0), of which 0.6. 0x089B1994: 130-170 us a call on the map, 47-63 in
  battle. ATRAC: about 250 frames in 5 s decoded ahead and ready, 2-3 on the
  game thread, but 13-42 ms a second waited for decoding ahead.
- **ATRAC calls that never use the decoder do not wait for it**
  (hle_atrac.cpp: `needs_decoder`): sceAtracGetStreamDataInfo,
  GetRemainFrame, GetNextSample, GetNextDecodePosition, GetSoundSample,
  GetLoopStatus, GetBitrate, GetSecondBufferInfo, GetBufferInfoForResetting,
  GetInternalErrorInfo: none of them, nor any helper they call, touches a
  context's decoder, its frame decoded ahead, next_frame or cached, the only
  things the worker uses while it decodes outside the lock. They still take
  the lock. sceAtracAddStreamData keeps waiting (store_added uses them).
- **The dispatcher counted everywhere** (runtime.cpp): `tally_dispatch` in the
  two dispatch loops the game runs (test 191 had it in the third only, so no
  [dispatch] line came) and in `Runtime::invoke_chained_call` (calls through a
  register, and direct calls that leave the fast path).
- **The game code at -Os** (`build.sh`: `GENERATED_OPT` default `s`): the
  reviewer's step 4. Executed-instruction cuts never moved the time (tests 98,
  109); if smaller code does, instruction fetch is the stall, and code layout
  (hot functions together, cold paths apart) is next.

## Test 191 (game thread: ATRAC and the dispatcher measured)

- **ATRAC decoding ahead** (hle_atrac.cpp): an `[atrac]` line every 5 s with
  where the game's frames came from (`AheadTally`: decoded ahead and ready,
  decoded on the game thread with its ms, warm-up frames after a seek, the ms
  the game waited under the lock for a frame being decoded ahead); the
  decoding-ahead thread at priority 0x50, above the SAS mixer's 0x60 on the
  system core. Why: test 190's log, sceAtracDecodeData 0.9-3.3 ms a frame on
  the game thread in battle (2-4% of [hot]) with decoding ahead in place, and
  no line saying whether it served anything.
- **The dispatcher counted** (runtime.cpp: `tally_dispatch` in the dispatch
  loop, `Runtime::take_dispatch_counts`; stall_watchdog.cpp: the `[dispatch]`
  line beside `[hot]`): entries a frame, the share that are returns (the
  address entered equal to $ra), and the twelve addresses entered most, a
  frame. The profiles' 17-22% "knew only the function the dispatcher entered"
  are samples in game code whose function the dispatcher entered (the
  profiler's chain then has no callers), not time spent in the dispatcher;
  each entry does cost two lookups and a snapshot of seven registers and the
  thread's name for error reports, so many entries a frame would cost real
  time. The line says how many.
- **Calls a frame of 0x089B1994 and 0x089B2DE8** (the `[calls]` line): a
  counter at each one's entry (`psprecomp::count_call`, corpus_abi.hpp; the
  hooks `d012::count_089B1994` and `d012::count_089B2DE8` in
  vita/natives/d012_hot_natives.hpp return false, so the generated code runs
  as it is). For the reviewer's step 3: whether their cost follows the number
  of characters (enemies run out of view too, so the camera says nothing).
  apply_hot_natives.py: an entry found by its own name (its check and its
  guard against hooking twice looked for "native_" only).

## Test 190 (the list measurement out)

Made on test 189.

- **What test 189 showed** (the user: a lower frame rate): battle seconds'
  median 21.7 fps (test 188: 20.4) against test 185's 26.3; the game's own
  code the same (35.8-38.5 ms against 36.6) but waiting on the renderer
  10.3 ms a frame (test 185: 0.3); the list reader 39.5-40.0 ms of work a
  frame in the slow windows against 28.1. Test 188's measurement (a hash a
  command; a map lookup and a clock read at each called list's end, about
  a thousand a frame) made the difference. The resumes: clocks set again
  at 58.0 and 65.4 s, the game's time a frame the same before and after.
- **Out**: ge_state.cpp and .hpp as in test 185.
- **The shadow check on** (ge_state.cpp: g_shadow_on true, one call in
  1009, was 251 when switched): a sampled called list's replay compared with
  its decoding, said in the renderer's 5-second lines ("compiler shadow").
  Nothing drawn changes. One in 1009 (about one a frame) keeps its cost on the
  list reader small.
- Checked: every source compiles as before; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 189 (clocks after a resume)

Made on test 188.

- **What test 188 showed** (Replay 17): in battle 97.9-98.5% of called
  lists had their words as at their last call (bone data aside); their
  draws 89-90% of all draws, nearly all in unchanged lists. The reader's
  "waiting for room" (the pipe to the drawing thread full) 0.0% throughout.
- **Clocks after a resume** (vita_platform.cpp): apply_clocks (CPU 444, bus
  222, GPU 222, crossbar 166) at start, and in the status thread on each
  SCE_APPMGR_SYSTEMEVENT_ON_RESUME (sceAppMgrReceiveSystemEvent), said in the
  log. SceAppMgr_stub linked (vita.cmake).
- **"Set the clocks"** (Engine settings, kept between starts; g_set_clocks):
  on, as above; off, apply_clocks leaves the clocks alone, at start and on a
  resume. Switching it on sets them at once. The start's clock line says
  which.
- Checked: vita_platform.cpp compiles for the Vita against stand-in SDK
  headers (now with psp2/appmgr.h) with no new errors or warnings; the
  format check. Not built with VitaSDK, not run.

## Test 188 (lists: unchanged words measured)

Made on test 185.

- **What test 185 showed**: the list reader handing draws over 29.9% of its
  time (27.6-29.8% in tests 183-184): no change. Battle draws are almost all
  GPU-vertex (one CPU-vertex draw a scene): their vertex and index vectors
  are empty, so moving them saved nothing.
- **Called lists' words** (ge_state.cpp): each list entered by a CALL keeps
  a hash of its command words, a BONEMATRIXDATA word counting by its
  command only, and its draws; at its RET, the hash and word count compared
  with the same list's last call. Every 5 seconds: calls, the share
  unchanged, changed and first seen, and the share of all draws in called
  lists and in unchanged ones ("[lists]").
- Checked: ge_state.cpp compiles for the Vita against stand-in SDK headers
  with no new errors or warnings; the host tests; the format check. Not
  built with VitaSDK, not run.

## Test 185 (list reader: the hand-over)

Made on test 184.

- **What test 184's profiles showed** (Replay 17, -O3, three rounds:
  25.2, 23.7, 25.6 fps): the game thread 28.8-32.2 ms of its own code a
  frame, flat (its most on its own 1-2 ms); the list reader 23.4-27.2 ms
  of work a frame, a quarter of it handing draws over; the game in
  sceGeListSync 1.5-3.6 ms a frame.
- **Geometry moved, not copied** (hle_media.cpp, ge_pipe_draw): a draw's
  vertex and index vectors swapped into its pipe slot, full or light; the
  reader gets the slot's old vectors, cleared at its next draw
  (draw_primitive and draw_patch clear call_; a merged run's record is
  assigned whole). GeState::DrawSink takes the draw as non-const.
- Checked: hle_media.cpp and ge_state.cpp compile for the Vita (stand-in
  SDK headers) with no new errors or warnings; the host tests (merge draws
  included); the format check. Not built with VitaSDK, not run.

## Test 184 (renderer comments)

Made on test 183.

- **Comments** (PortableKit/host/gpu, every file): one sentence of what the
  code does; test numbers, timings, earlier versions and reasons out
  (1,981 comment lines to 737). The code unchanged: each file's text with
  its comments stripped is identical before and after.
- **Shaders**: the shipped ones (frag_exr3, the main vertex program, the
  fragment and GPU-vertex variants named by key) are all in use. The six
  the removed layer and depth test compiled on the card are not.
- Checked: every source compiles as in test 183; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 183 (the effects layer out)

Made on test 182.

- **What test 182 showed** (the user): every orb effect wrong, EX Burst's
  layers wrong, the frame rate unchanged. The log: in the fight's slow
  windows (35 of 64 slower than 36 ms) the frame's length is the game code's
  (45-64 ms a frame) while the renderer's own work is 19-33 ms and the game
  waited on it 0-7 ms; per second, the game thread in its own functions
  (0x0889DC30, 0x0889BEB0, 0x089B1994...) and sceAtracDecodeData (4-9%), in
  sceGeListSync about 1%: the GPU is not what these frames wait on. And a
  layer of its own cannot keep the draws' order (orbs and EX Burst mix
  added and blended pieces in order).
- **Out** (the user): gxm_renderer.cpp and .hpp are test 159's again (before
  tests 160 and 169-182: the screen scenes' census, the depth test, the
  readable screen depth, the effects layer, its routing, held draws, read
  backs and checks), with test 176's account of video memory put back
  (gpu_alloc, gpu_free, say_cdram). vita_platform.cpp: the top right tap and
  the Engine settings rows "Effects at half size", "Readable screen depth"
  and "Cut effects to what they draw" (cutting effects stays on, as it is at
  every start). hle_media.cpp: the SELECT menu's "Test depth for an effects
  layer". tests/effects_layer_math.py. Engine settings keep "4x
  anti-aliasing", "Cross confirms" and the benchmark marks.
- Kept: the save menus' redraw where they changed (tests 169-170), printf
  into the log and the format check's rule (166), the cleanups (158, 168,
  169).
- Checked: every source compiles as in test 182 (stand-in SDK headers); no
  caller of a removed function left; the host tests; the format check. Not
  built with VitaSDK, not run.

## Test 182 (effects layer: effects only)

Made on test 181.

- **What test 181 showed** (the user, with two screenshots): depth wrong in
  the layer; the HUD and the assists gone at times; the damage numbers,
  "Hit", "Dodge" and move names soft and at times gone; the frame rate as
  before. The layer took every draw of the effects scene: those texts are
  3D sprites drawn there, among the effects; a depth clear there went into
  the layer only. (The user asked for the effects only. A frame-rate
  comparison of layer on and off from this log is not fair: the off
  seconds were other moments. The first core's load in the screenshots is
  the screenshot being saved.)
- **Effects only** (route_layer): the layer takes the draws that add light
  (blending on, adding, the destination's factor one, the source's not the
  destination's); every other draw while it is open is held (HeldDraw: the
  record copied, its bones copied out of the pipe's slot) and drawn on the
  screen after the layer is laid on, in order (replay_held: in submit after
  submit_draw, and in flip before the frame's last scene ends: outside
  submit_draw, whose prepared draw a replay would write over). A clear goes
  into the layer and is held for the screen too. A partial 2D draw, one
  reading the screen or one for another surface closes the layer and is held
  after the others. Repeated draws take the full way while it is open. The
  300-frame line counts the draws held.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; each call checked in its function;
  the host tests; the format check. Not built with VitaSDK, not run.

## Test 181 (effects layer: draws writing no colour)

Made on test 180.

- **What test 180 showed**: its three checked layers (51.05-51.25 s, 39-71
  draws) were the battle's opening fade: additive draws (As, one), three
  over (As, 1-As) and one with blending off over the whole screen, the
  fade's grey (238, 221, 204 a frame); read back alpha 0 and that grey
  everywhere, and the screen after the composite that grey, as the game
  draws it. Then the layer opened 290-300 times in 300 frames, 45-48 draws
  each, at screen scene 4: unchecked.
- **Draws writing no colour** (fragment_program_for): the layer's rules
  wrote its alpha (what shows through) for every draw; a draw writing no
  colour, only alpha (masks), changes nothing seen on the screen but in the
  layer left nothing showing and no light: black. Such a draw now writes
  nothing in the layer (mask 0); one writing colour writes the alpha too.
- **The checks after the first 300 frames** of the layer (Layer::ready_frame)
  and each draw kind's colour mask said.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 180 (effects layer: the heavy layers checked)

Made on test 179.

- **What test 179 showed**: its three checked layers (50.76-50.95 s, the
  battle's first frames, one draw each, the glow): the screen's light 323.9,
  322.1 and 343.9 before the layer, the same after an empty screen scene and
  after the composite (the middle pixel too): resuming the screen and the
  composite keep the picture. At those frames' end 765 (all white): the
  battle's fade-in. Then the layer held 53 draws a frame (15,990 in 300
  frames), all at screen scene 4, closed by the HUD: unchecked. The user's
  earlier screenshot: black, but the HUD (drawn after the layer) and the
  large effects: a draw in the layer leaving nothing showing, it seems.
- **The black: a multiplying draw taken for opaque** (fragment_program_for;
  the reviewer): the layer's alpha rule looked at the destination factor
  only, so a draw multiplying the screen (source the destination's colour,
  destination zero: darkening and tinting overlays, one over the whole
  screen every frame) was taken for opaque: alpha 0, and colour 0 (the
  layer's own, beneath it, 0): the screen black but for what is drawn after
  the layer. A draw whose source factor is the destination's (its colour or
  alpha, or their inverses) now keeps what shows (alpha ONE), as other draws
  needing what is beneath do (approximated: it darkens only the layer).
- **The heavy layers checked** (close_layer): the first three of 20 draws or
  more: read back (alpha and colour ranges and shares), every blending used
  in it with its count (the GE's on/off, factors, equation; GXM colour and
  alpha factors; fragment_program_for gathers them, up to 24 kinds), the
  screen's light before the layer (read at every opening until then), after
  the composite and at the frame's end. The empty screen scene check left
  out (it kept the picture), and test 178's draw-by-draw lines.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 179 (effects layer: the screen at each step)

Made on test 178.

- **What test 178 showed**: the layer opened from the battle's start
  (89.52 s; every frame: the effects scene begins with the glow); its one
  draw of the first opening blended as meant (the GE's As, one, add; GXM
  colour add SRC_ALPHA, ONE; alpha add ZERO, ONE); read back, the three
  layers alpha 255-255 and rgb 0 everywhere (0xFF000000): nothing that
  should change the screen; the screen black from then to the end (92.6
  s). So the black is in the composite or the screen scene after it.
- **The screen read at each step** (say_screen; the first three layers):
  its average light and middle pixel before the layer opens, after an
  empty screen scene begun and ended (does resuming the screen keep the
  picture? the same as leaving the composite out, the reviewer's second
  step), after the composite (does the composite pass wipe it?), and at
  that frame's end (flip, after its last scene: does anything later in the
  frame?).
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 178 (effects layer: read back)

Made on test 177.

- **What test 177 showed**: switched on at 208.95 s; ready at 214.85 (main
  memory); opened 20 times in 300 frames, all as screen scene 4, 3 draws
  each, closed by the HUD; the screen black (the user); the game ran on at
  30 fps. A black screen is the composite's rgb + screen x a with the
  layer's alpha 0 and no light: its memory as allocated (zeros, the clear
  not done), or a draw in it leaving alpha 0 everywhere.
- **The first three layers read back** (close_layer, after the layer's
  scene, the GPU finished): the share of pixels with alpha 255, 0 and
  between, the middle pixel, the average light. One nearly all alpha 0 and
  dark switches the layer off, said.
- **The first three openers' blending said** (route_layer): source and
  destination factor, equation.
- **The first opening's draws said** (fragment_program_for, the reviewer):
  for each (up to 8), the GE's blend (on or off, source and destination
  factor, equation) and the GXM blend chosen for it in the layer (colour and
  alpha function and factors, the mask). With the read-back's alpha and
  colour ranges and averages (also added): alpha near 0 names the draw
  whose rule is wrong; near 255 with the screen black puts it in the
  composite or the screen scene after it.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 177 (effects layer: its opener)

Made on test 176.

- **What test 176 showed**: the layer ready at 161.5 s (both surfaces in
  main memory); then opened 370-581 times in 300 frames (1.2-2 a frame),
  3,217-52,934 draws in it, closed by the HUD 133-295 times and at a scene's
  end 33-300. The stage, the characters and the HUD not drawn but under
  large effects, the frame rate as before (the user). The censuses (tests
  172-173): screen scenes 1 and 4 begin with a whole-screen 2D draw, scene 5
  often: it opened on the HUD's scene too, and an opaque first draw leaves
  nothing of the screen showing (its alpha 0 everywhere). Video memory at
  its first refusal (135 s): 77,824 KiB held, textures 40,960, display
  12,288, depth 8,192, off-screen 7,168 and their depth 5,120, feedback
  4,096.
- **The opener** (route_layer): a whole-screen 2D draw that reads an
  off-screen buffer (the glow, as the census's screen#4 begins), blends
  (its destination factor not zero), does not read the screen; once a
  frame (Layer::this_frame, cleared in flip). The 300-frame line counts the
  screen scene it opened as.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 176 (effects layer: its memory)

Made on test 175.

- **What test 175 showed** (and the reviewer): the layer about to open at
  140.59 s, the battle begun (multisampling off at 140.53; the "not
  opened" lines before were one-time reasons at other moments); its colour
  surface allocated in video memory, its depth (768 KiB) refused
  (0x80024309), and the layer off for the session (layer_ready kept its
  first answer). Video memory refused the game's off-screen buffers too
  ("no memory for d012_offscreen", 1024 KiB, at 211 s), as in eleven logs
  since test 137: draws into such a buffer are left out.
- **The layer's memory** (layer_ready): main memory first (USER_RW_UNCACHE;
  the GPU draws a scene in tiles on the chip and writes out the finished
  tiles only: the layer's depth is never stored, its colour 0.5 MB once a
  scene), video memory if main memory refuses. On no memory: what was
  allocated given back (gpu_free) and tried again 600 frames later. The
  programs are made once; any other refusal leaves it off.
- **The screen's depth read where it is** (open_layer; the reviewer): the
  layer's view of it (a texture) made again at each opening from the depth's
  memory and width as they are then: the depth-memory setting moves the
  buffer and gives the old block back, which the layer's view made once
  would have gone on reading (a crash or a hang on the Vita).
- **A refusal after the memory gives it back** (layer_ready's fail; the
  reviewer): the colour, depth and quad memory, and the render target if
  made.
- **The off-screen buffers** (no change): each refusal of video memory in
  those eleven logs was followed by the buffer in main memory
  (offscreen_alloc's fallback, "is in main memory (video memory is
  full)"): their draws were not left out; the "no memory" line is the
  first try's.
- **Video memory accounted** (gpu_alloc, gpu_free, say_cdram): its blocks
  kept by name and size; the first block video memory refuses, the log
  lists them by name, with their sizes and the total.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 175 (effects at half size, wired)

Made on test 174.

- **What test 174 showed**: the tap switched (68.2-283.4 s, many times),
  the screen's depth went linear, multisampling was off, the effects scene
  began with a whole-screen 2D draw (its one CPU-vertex draw; depth loaded
  and stored), yet "opened 0 times" in every 300-frame line and no "ready".
  The routing had been put in by matching two lines that are in
  repeat_draw as well as submit_draw, and went into repeat_draw only: the
  path of repeated GPU-vertex draws, whose vertices it cannot see; the main
  path had none.
- **route_layer** (gxm_renderer.cpp): the routing as one function, called
  in submit_draw after prepare_draw and before the draw's program is chosen
  (variant_key, fragment_program_for, which read g_layer_drawing), so the
  draws opening and closing the layer get the program of the mode they are
  drawn in (the reviewer: placed just before emit_draw, they got the other
  mode's). A repeated draw (repeat_draw: its program chosen with the last
  full draw) cannot change the layer's state: one that would close it takes
  the full path. open_layer and close_layer make g_repeat invalid
  (forget_repeat), so no repeat carries a program across a change.
- **open_layer says why it does not open** (once a reason): multisampling
  on, the screen's depth not linear yet, not stored between its scenes, or
  the frame's first screen scene.
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 174 (effects at half size)

Made on test 173.

- **What test 173 showed** (60 probe frames, screen#4): rule C 124.7 Mpx in
  all, 71.8 in opening runs (58%); opening runs ended by the scene's end 28
  times, a draw needing what is beneath 22, the HUD 10. The heaviest frames
  (13.8 and 13.3 Mpx) ended at draws 95 and 114 of about 190 by a draw
  needing what is beneath. The user chose the layer taking those too,
  approximated, and a tap in the top right corner to switch it.
- **The effects layer** (gxm_renderer.cpp): 480 x 272, A8B8G8R8 (its rgb
  the light its draws add, its alpha how much of what is beneath still
  shows) and a tiled S8D24 depth; three programs of its own (a vertex
  program passing position and texture coordinates; the depth copy, the
  screen's linear S8D24 read as U8U8U8U8_ABGR, the farthest of each 2 x 2
  written with depth replace, the colour cleared to (0, 0, 0, 1); the
  composite, rgb + screen x a). Opened in place of the screen scene a
  whole-screen 2D draw would begin, but not the frame's first screen scene,
  with multisampling off, the depth linear and stored; before the draw is
  emitted, so its program has the layer's blending. 3D draws and
  whole-screen 2D ones stay in it (a half-size viewport; region clips
  halved); a partial 2D draw or one reading the screen closes it, as does
  any end of the scene (end_scene closes it first): the layer's scene ends,
  the screen's begins, the layer is laid on. In the layer the alpha blend:
  kept by an added draw, times 1 - As over, times As for a constant-alpha
  plan, zero beneath an opaque one, kept by one needing what is beneath
  (approximated); alpha always written; such programs cached apart (key bit
  62, the alpha function in the key). A line every 300 frames: layers
  opened, draws in them, why they closed.
- **The switch**: a tap in the top right corner (touch x 1440 or more, y
  under 272; a tap on the left half still swaps the status screen), or
  Engine settings, "Effects at half size" (off at every start); on, it
  makes the screen's depth readable (linear) too.
- tests/effects_layer_math.py: 100,000 random sequences of added, over,
  opaque and constant-alpha draws: the layer laid on equals drawing them
  directly to 1.3e-15 (a wrong alpha rule, 1.0); the depth decode exact.
- Checked: the changed files compile for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 173 (effects layer: the opening run)

Made on test 172.

- **What test 172 showed** (60 probe frames): screen#4, rule A, median 1
  run (86 draws, 0.19 Mpx); the heaviest 12.23 Mpx in 3 runs, 10.38 in 3,
  3.92 in 3, 3.33 in 1, 3.03 in 1; rule B about 0.5 Mpx more. Other scenes
  little (screen#1 0.20 Mpx in 4 runs). The heavy frames' screen#4: one
  whole-screen 2D draw, then 3D only (69-368), at times a whole-screen draw
  last; no HUD (in screen#5). With a split each way about 3.6 ms (test
  146) and the layer's own work about 1.5 ms, three runs cost about what
  the heaviest frame would save (9 Mpx at about 1.7 ns), and a light frame
  would lose. A run that opens the scene needs no split of its own.
- **Rule C** (the probe report): any draw but a partial 2D one and one
  needing what is beneath (opaque draws fit a layer: the light set, none
  of what is beneath showing). Its runs, draws and pixels, and the opening
  run: draws and pixels from the scene's first draw, and the draw that ends
  it (its place, 1-based, of the scene's draws, and its kind: a partial 2D
  draw, one needing what is beneath, one reading the screen, or the scene's
  end).
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 172 (effects layer: routing census)

Made on test 171.

- **What test 171 showed**: "Readable screen depth" on at 162.9 s (and
  left on). Probe frames' GPU time a million pixels: tiled (89-130 s) 3.29
  ms, linear (185-227 s) 3.20 ms; screen#1 12.0 against 12.1 ms; median
  26.4 against 26.3 fps (later linear windows 2.96-3.58 ms a million pixels,
  as content varies). Nothing looked different (the user). The depth test:
  the quad at 0.25 stored 0x00400000 (0.25), the depth-writing program
  0x00C00000 (0.75).
- **The layer's routing, simulated** (the probe report, a line a screen
  scene with any): in the order drawn, runs of draws a layer would take.
  Rule A: 3D, blended over or added, testing depth and not writing it. Rule
  B: A, and 2D over the whole screen blended over or added. A run ends at
  any other draw. Runs, draws and pixels for each, and the effects that
  write depth (a layer could not pass that on).
- Checked: gxm_renderer.cpp compiles for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format
  check. Not built with VitaSDK, not run.

## Test 171 (screen depth)

Made on test 170.

- **What test 170 showed**: the save menus 10.9-15.2 ms a move (from 24-28;
  the replays' list at 60 fps, the user), the background put back in
  2.9-5.1 ms and the copy to the screen 2.2-3.6 ms (from 9.8-10 and 8.0-8.3);
  a new list's first redraw 112-161 ms, whole, as meant. The depth test: the
  program writing depth compiled, sceGxmProgramIsDepthReplaceUsed yes, and
  it wrote 0x00C00000 everywhere (0.75 in the low 24 bits); a linear S8D24
  surface accepted, its depth stored: the depth in a word's low 24 bits,
  the stencil in the top 8. Its first scene gave 0x00FFFFFF (1.0) for a quad
  at 0.25: sceGxmSetViewport takes the depth's offset before its scale, and
  they were passed swapped (scale 0, offset 1).
- **"Readable screen depth"** (Engine settings, off at every start;
  `g_linear_depth_wanted`): the screen's depth laid out linearly
  (SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR) instead of tiled, switched between
  frames as multisampling is (the GPU finished with the buffer first; back to
  tiled if refused, and said). To measure its cost: an effects layer at
  half size would read it. Its memory, sized for whole tiles, holds the
  linear layout.
- **The depth test's viewport**: offset 0, scale 1 (depth = z).
- Checked: the changed files compile for the Vita against stand-in SDK
  headers with no new errors or warnings; the host tests; the format check.
  Not built with VitaSDK, not run.

## Test 170 (save menus, depth test)

Made on test 169.

- **What test 169 showed**: sceClibMemcpy did not make the dialogs' copies
  faster (the background 9.8-10.0 ms, the copy to the screen 8.0-8.3 ms; the
  game and the GPU run behind the dialog): it is how much is copied. The
  replays' list (64 rows, 21 saves): 27.7-28.2 ms a move, its list read in
  176-191 ms (PARAM.SFO 135-150 ms), its pictures 260 ms of decoding over
  the first moves; the game's saves: first redraws 112-160 ms. The census by
  blend (72 probe frames), screen#4's 3D a frame: added 103 draws 1.47 Mpx,
  over 18 draws 0.43 Mpx, opaque 8 draws 0.01 Mpx, needing what is beneath 3
  draws 0.04 Mpx: 98% of the effects' pixels added or over. A layer of them
  keeps, a pixel, the light it adds and how much of what is beneath still
  shows (each over multiplies that by 1 - As); laid on the screen, that is
  what drawing each on it gives, in any order.
- **Dialogs redrawn where they changed** (vita_platform.cpp): `fill`,
  `psp_text_plain`, `dialog_background` and the save pictures mark their
  rectangles on the dialog's canvas (`Damage`: a span of columns a row); a
  redraw puts the background back over the last redraw's marks only, and
  `present_dialog` copies to the screen buffer shown next the spans marked
  now and two redraws before (what that buffer still holds). Whole copies for
  a new background (a new dialog or page) and until both buffers hold dialog
  pictures; any other screen's present makes them whole again.
  tests/dialog_damage_tests.cpp models it: 20,000 random redraws exact;
  leaving out the older spans, or the restoring, fails nearly every one.
- **A depth test for an effects layer** (gxm_renderer.cpp,
  `run_depth_probe`; the SELECT menu's "Test depth for an effects layer",
  run once at the end of a frame): programs of its own (a vertex program
  passing the position through, a plain fragment program, and one writing
  depth with `out float depth : DEPTH`), whether that compiles and
  sceGxmProgramIsDepthReplaceUsed; a 64 x 64 target with a linear S8D24
  depth surface in uncached memory, stored at the scene's end; a quad at
  depth 0.25, then the depth-writing program at 0.75, each read back (the
  middle word as depth in the high and in the low 24 bits). The renderer's
  bound state is forgotten afterwards.
- Checked: the changed files compile for the Vita against stand-in SDK
  headers (now with the linear depth type, the read-write memory attribute,
  the background depth and depth replace); every source as in test 169; the
  host tests; the format check. Not built with VitaSDK, not run.

## Test 169 (tidying, save list, effects census)

Made on test 168.

- **The voice**: in test 168's session (the Japanese voices feature out)
  still no voice; no SAS voice started (the key-on lines now reach the log:
  none); the title's second ATRAC3 clip (2.6 s) is loud for its first five
  frames only, a hit, not a line. The user: the official PSP bubble and
  Adrenaline do not play the voice now either. The game's own choice.
- **The diagnostics out** (tests 162-167): every file opened in the first
  45 s (hle_io.cpp), SAS key-ons (sas_core.cpp), ATRAC's setup and decode
  lines (hle_atrac.cpp; kept: why a frame fails to decode), every call's name
  (stall_watchdog.cpp), the loudness on the way out (hle_media.cpp), the
  feeder's lines and the 40-second recording (audio_sink.cpp). Each file is
  as before test 162 but for log_printf and that one line.
- **The save list's copies** (vita_platform.cpp, `copy_bytes`): the dimmed
  background into the canvas and the canvas to the screen (2 MB each; 9.4
  and 8.0 ms of a 24 ms redraw in test 166's log, about 220 MB/s) with
  sceClibMemcpy, the system's copy, for newlib's memcpy. SceLibKernel_stub
  linked by name (vita.cmake). The "[dialog]" line measures both, and now
  names its dialog (its title's first 40 characters and its rows): the
  game's saves, the replays (21 saves, 52 ms a redraw in test 151's log) and
  the custom quests (in no log yet) are timed apart.
- **Host audio tracks out** (the user: the PC port's music features are not
  used): host/audio/host_audio.cpp and .hpp, their line in PortableKit.cmake,
  and their part of hle_atrac.cpp (the stand-in's "PKHA" chunk, the frames
  taken from a host file, the decoding ahead skipping such tracks). Nothing
  registered a track: the code never ran.
- **The music features' documents** (the code went before): README.md's mod
  folder, BGM playlist selector and Battle BGM Maker, and the playlist's
  section; port/README.md's rows for files no longer there (d012_mods,
  d012_json, d012_bgm_playlist, d012_loading_layout, d012_mod_manifest,
  bgm_maker/) and for variables no code reads (the mods' and the playlist's,
  D012_BLOOM; D012_DECOMP_VERIFY's row kept); CONTRIBUTING.md's mods
  paragraph; setup.md's two rows; the links in right-stick-camera.md,
  d012_decomp_harness.hpp and d012_dlc.cpp. The patch history keeps what it
  records.
- **The effects census, by blend** (the probe report): a third line for each
  screen scene with 3D draws: those blending over (As, 1-As), added (to a
  destination of one), opaque or replacing, and needing what is beneath (a
  factor of the destination's colour or alpha in the source, of the
  source's colour in the destination, or an equation other than add), with
  their pixels. Test 162's census (60 probe frames): screen#4's 116 3D draws
  all test depth and none comes after the HUD began; none reads the screen
  (1.6 a frame read the glow buffer); whole-screen 2D draws come after the
  HUD 0.5 a frame. A layer of the effects would need a half-size depth: the
  depth buffer is S8D24, tiled (not readable as a picture as it is).
- Checked: the changed files compile for the Vita (stand-in SDK headers, now
  with psp2/kernel/clib.h) as before; the host tests; the format check. Not
  built with VitaSDK, not run.

## Test 168 (port)

The Japanese voices feature removed. Made on test 167.

- **What test 167 showed**: its recording of what goes to the Vita's audio
  port (ux0:data/D012/sound_first_40s.wav, 40.4 s): a swell from 15.5 to 20 s
  (the logo's sound, the 5.8 s ATRAC3 clip), then the title music; no voice
  (the user). The game does not play the Square Enix voice: the decoding,
  the game's mixing and the port lose nothing.
- **The feature out** (the user: added by the PC port, not used on the
  Vita): d012_voices.cpp (a file provider serving the voices of a chosen
  Japanese disc), d012_voices_menu.cpp (two records of its own put into the
  game's option table after Voice, option 0x0E, its strings into the menu
  text, and hooks on the game's copying of option values between the save and
  the Options screen, main 0x088F472C, 0x088F475C, 0x088F4790) and
  d012_voices.hpp; their lines in port/CMakeLists.txt; the include and the two
  install calls in d012_hle.cpp; README.md's section and screenshots;
  docs/port/japanese-voices.md and its line in docs/port/README.md. (The
  patch history and the region and platform notes keep what they record.) A
  disc chosen before stays in settings.ini, read by nothing.
- The recording of the first 40 seconds stays for this test.
- Checked: d012_hle.cpp compiles for the Vita (stand-in SDK headers); every
  other source as before; the host tests; the format check. Not built with
  VitaSDK, not run.

## Test 167 (sound)

The first 40 seconds of sound recorded. Made on test 166.

- **What test 166 showed** (two sessions): the Square Enix voice (ATRAC3,
  set up at 18.3-19.5 s) decoded in order, every frame, a loud voice: at most
  12 of a frame's 2,048 samples at +-32,767, most none, rising from frame 13 to
  its loudest at 61-97 and fading by 241. The game's output: at most 17 of
  16,384 samples at the limit in a window. What reaches the Vita's port: the
  same, 1,961 at 19.1 s, 5,607 at 19.6 s, 32,768 at 20.1-21.1 s, then the
  music from about 22-23 s; nothing dropped, nothing silent, no grain
  refused. Not heard (the user); the music is. The save list's redraws
  (moving through saves): 23.8 ms each, the thread running 20.5 ms of it,
  never pushed off its core; the dimmed background's copy 9.4 ms, the copy to
  the screen 8.0 ms, the rest 6.4 ms; the saves' pictures 35-68 ms of decoding
  in all (the first redraws up to 163 ms).
- **The recording** (audio_sink.cpp; Vita only, without AUDIO_DUMP): what the
  sound thread hands to sceAudioOutOutput, the first 40 seconds, to
  ux0:data/D012/sound_first_40s.wav (the sink's own WAV writer, its sizes
  rewritten each second), closed after 40 s and said in the log.
- Checked: audio_sink.cpp compiles for the Vita against stand-in SDK headers
  with no errors or warnings; the host tests; the format check. Not built with
  VitaSDK, not run.

## Test 166 (logging, save list)

printf into the log; the save list's redraw time taken apart. Made on test
165.

- **What test 165 showed**: the voice not heard (the user); the game's output
  as in test 164 (full scale from about 20.1 to 21.0 s). Its lines on what
  reaches the Vita's audio port were not in the log, nor any printf line in
  any log: on the Vita the log is std::cout and std::cerr (their buffers,
  vita_platform.cpp), and C's stdout and stderr go nowhere. So test 162's SAS
  key-on lines were never seen either (that no SAS voice sounds at the logo
  rests on test 164's measure of SAS's output, through std::cerr: silent).
  The save list, moving through saves: 30-34 ms a redraw (41 and 79 in three
  seconds), the first up to 304 ms.
- **printf into the log** (include/psprecomp/log_printf.hpp: log_printf to
  std::cout, log_eprintf to std::cerr, each with the printf format
  attribute): the 35 printf calls in what the Vita builds (hle_media,
  audio_sink, sas_core, fast_loading, load_trace, soft_raster, frame_stats,
  d012_camera, d012_decomp_pad, d012_brave_pool_guard, d012_math_check) and
  three fprintf(stderr) (src/extra_instructions.cpp, src/guest_memory.cpp,
  d012_decomp_pad.cpp). The header is in include/, so the runtime and the
  PC tools use it too.
- **The format check** (tools/vita_format_check.py) also fails on printing
  through C's stdout or stderr (printf, puts, fprintf or fputs to stdout or
  stderr) in what the Vita builds; port-src/tools (PC tools) not scanned. A
  planted printf and fprintf(stderr) in src/ are caught, a snprintf not.
- **The save list's redraws** (vita_platform.cpp, the "[dialog]" line): how
  much of each redraw the status thread ran (its run clocks) and how often it
  was preempted (it is on the third core, the renderer's drawing thread's
  too), and the time in the dimmed background's copy, the copy to the screen
  and the saves' pictures' decoding (in or between redraws). (A first guess,
  the text's divisions by 255, was not taken: GCC makes a division by a
  constant a multiplication, with no divide instruction needed.)
- **The voice at the limit** (the reviewer, from test 165's log): from about
  20.1 to 21.0 s the output's loudest sample is 32,767-32,768. A loudest
  sample at the limit says one sample reached it in that window, not that the
  sound stayed there (a loud voice with peaks gives the same). Now counted:
  in the output line, the samples at +-32,767 of all those sent
  (hle_media.cpp); and for a plain ATRAC3 track, every frame of the clip (up
  to 400; 40 for other tracks), its samples at the limit and whether it was
  decoded ahead or when asked for (hle_atrac.cpp, `g_frame_from_ahead`). Stuck
  at the limit points at our ATRAC3 decoding (the reviewer: the decoding
  ahead, or the joint-stereo flag); peaks only, past the output. (The decoding
  ahead is not decoding a frame twice: its worker drops a queued frame that is
  not the decoder's next.)
- Checked: the changed files compile for the Vita (stand-in SDK headers) and
  a PC with no new errors or format warnings; the runtime rebuilt from the
  changed src/ and the host tests linked to it; the format check. Not built
  with VitaSDK, not run.

## Test 165 (sound)

What reaches the Vita's audio port, logged. Made on test 164.

- **What test 164 showed**: the clip the game plays with the Square Enix
  logo (set up at 19.41 s, plain ATRAC3, 5.8 s) is the voice (the user: it
  plays along with the logo, and nothing is heard there). It leaves the game
  loud: the game's own buffer and what sceAudioOutput2OutputBlocking sends
  out from 228 at 19.8 s to 12,299 at 20.8 s and 32,767-32,768 (full scale)
  from 20.9 to 21.9 s, at the output's full volume (0x8000); SAS adds nothing
  (no voice of its own) and its volumes are 0x1000/0x1000. The music (23.09
  s) goes out the same way and is heard. The title voice of test 163's
  session (a 2.6 s clip at 23.05 s) was not set up in this one.
- **Not it**: fast loading never ran (no "[load] fast"), and it drops only
  samples quieter than audible; a producer's cursor behind the device is moved
  ahead, and the output call is paced on what the device took (no ring
  overflow); the Vita port's volume is set once, after the settings are read,
  and never changed; the sink's pause is set only by the desktop menu (never
  on the Vita, before or after test 158).
- **What reaches the port** (audio_sink.cpp, `feed_vita`; the first 90 s,
  every 43 grains of 512 frames, about 0.5 s): the loudest sample handed to
  sceAudioOutOutput, the frames retired unplayed and those silent since, and
  a grain the port refused.
- Checked: audio_sink.cpp compiles for the Vita against stand-in SDK headers
  (their psp2/audioout.h now declares what it uses: no errors or warnings);
  the host tests; the format check. Not built with VitaSDK, not run.

## Test 164 (sound)

The sound's loudness on its way out, logged. Made on test 163.

- **What test 163 showed**: the voice tracks decode to sound. Track 0 (18.68
  s, plain ATRAC3, 5.8 s) from near silence to about 3,000 within its first
  second; track 2 (23.05 s, plain ATRAC3, 21,634 bytes, 2.6 s) at up to
  31,527 from its first frame (the title voice, it seems); the music (track
  1, ATRAC3plus) as loud, and heard. No frame failed to decode. No SAS voice
  started; all the game's sound goes out through sceAudioOutput2, after
  __sceSasCoreWithMix (an earlier session, test 162's, waited at the autosave
  notice until 418 s: its logging, the first 45 s, saw no title). The save
  auto-loaded at boot (GameData02, named by the game) has voices on.
- **Loudness on the way out** (hle_media.cpp; the first 90 s, every 16
  calls): in a "with mix" call the loudest sample of the game's own buffer
  before it, of SAS's output and of the result, and the volumes the game
  passed; and of what sceAudioOutput2OutputBlocking sends out, with its
  volume. (This port's "with mix" scales SAS's output by those volumes and
  adds the game's buffer whole; PPSSPP scales the game's buffer and adds SAS's
  output whole. With no SAS voice playing the result is the game's buffer
  either way; the volumes are logged to see.)
- Checked: hle_media.cpp compiles for the Vita (stand-in SDK headers) and a
  PC with no new warnings; the host tests; the format check. Not built with
  VitaSDK, not run.

## Test 163 (sound)

The voices' decoding logged. Made on test 162.

- **What test 162 showed**: no SAS voice started in the whole session; files
  opened at the start: PACKAGE_INFO.BIN, PACKAGE.BIN, OVL_MENU_APP.ELF and
  the DLC .edat files; two ATRAC tracks: at 20.88 s sceAtracSetDataAndGetID
  of a whole 48,707-byte file, 2 channels, frames of 192 bytes (plain ATRAC3,
  66 kbps), 257,535 samples (5.8 s), no loop; at 24.56 s an 875,492-byte one,
  frames of 376 bytes (ATRAC3plus), looping: the title music, which plays.
  Both set up without an error (the decoder took them). The Vita's FFmpeg
  has the ATRAC3 decoder (vita/build_ffmpeg.sh), and the build links it
  (music plays). A frame that fails to decode is silent, and said only for a
  streamed track: the short track, given whole, would be silent without a
  word.
- **Decodes said** (hle_atrac.cpp, sceAtracDecodeData; the first 45 s, a
  track's first 40): frame, position, samples, whether it decoded, the loudest
  sample handed to the game, the end, and where to.
- **A failing frame says why** (`load_frame`; the first 45 s, at most 20):
  its bytes not in the game's buffer, or the decoder giving no samples.
- Checked: hle_atrac.cpp compiles for the Vita (stand-in SDK headers) and a
  PC with no new warnings; the host tests; the format check. Not built with
  VitaSDK, not run.

## Test 162 (sound, file access)

What the game starts at the logos, logged. Made on test 161.

- **Why** (the reviewer, from test 161's log): the Square Enix video shows
  but its voice does not play. Over the logos (about 11-22 s) no file the game
  looked for was missing, no movie call and no ATRAC call (sceAtracDecodeData
  from about 24 s) showed, SAS mixed twice a frame, and files were read
  asynchronously: nothing failed, but nothing says what the voice comes from.
  Either the game never starts it, or it starts it through a path that plays
  silence (a SAS voice: volume, pitch, envelope or sample address).
- **The first 45 s after the start only:**
  - every file opened, found or not (hle_io.cpp, sceIoOpen and
    sceIoOpenAsync; at most 300; afterwards failures only, as before);
  - every SAS voice started (sas_core.cpp, `SasCore::key_on`; at most 200):
    voice, sample address and size, VAG, PCM or noise, looping, pitch,
    volumes, envelope (explicit, ADSR or none), and whether it ends at once
    for want of a sample;
  - ATRAC's data setup and release calls (hle_atrac.cpp, `finish_traced`; at
    most 100), traced or not;
  - every system call the game made, by name and count, every 150 frames
    (stall_watchdog.cpp, "[hle-calls]"): [hle-time] names only the eight
    that took longest.
- Checked: the Vita files compile against stand-in SDK headers (-Wformat=2
  on the new lines); the host tests; the format check. Not built with
  VitaSDK, not run.

## Test 161 (file access)

Each missing file named once. Made on test 160.

- **What test 160 did** (the user): the frame rate fell far; the Square Enix
  video showed, its voice did not. Its only change running outside a GPU
  recording: every missing file but DLC named each time the game looked for
  it, so a file looked for again and again (ms0:/PSP/SAVEDATA/ULUS10566Data
  among them) wrote a log line to the memory card each time.
- **Once a path** (hle_io.cpp, sceIoGetstat): a missing file that is not DLC
  is named the first time only, up to 256 paths; DLC (.edat) as before (eight,
  then "further missing .edat files not logged").
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests; the format check. Not built with VitaSDK, not run.

## Test 160 (renderer, file access)

Every missing file but DLC named; a census of the screen scenes. Made on test
159.

- **What test 159's session showed**: the Square Enix video at the start not
  playing, and its voice; the intro movie plays (with a new save: the user).
  No session's log since test 149 has a movie call before the intro, nor a
  failed open: the game does not try to open the video. The misses it
  logged at a start were the first eight file checks (sceIoGetstat) that
  found nothing, all DLC (.edat); the rest went unsaid. (A first guess, that
  test 154's cutting of quads hid the logo, was wrong: the video has its own
  sound, and both missing means it is not played.)
- **Every miss but DLC said** (hle_io.cpp, sceIoGetstat): a check that finds
  nothing is logged each time unless the path ends in .edat (those still
  after the eighth not said, "further missing .edat files not logged").
  Failed opens were already logged.
- **The screen scenes' census** (`ProbeDraw::pixels`, `through`, `reads`,
  `g_probe_reads`; the probe report): each probe frame, for each screen scene,
  its draws in the order drawn as runs of three kinds (3D; whole: 2D over 90%
  or more of the screen; part: other 2D, the HUD and text), each kind's draws
  and pixels, the 3D draws testing depth, the draws reading the screen or
  another drawn buffer, and the 3D and whole draws after the scene's first
  part draw (effects after the HUD has begun). Without the texture decoding
  test 156 did: probe frames as in test 159.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests; the format check. Not built with VitaSDK, not run.

## Test 159 (renderer)

Test 156's layer list out. Made on test 158.

- **What test 158 showed**: the user heard new audio stutter and stutters here
  and there. Seconds with a frame over 100 ms: 17.5% of play, against
  2.3-7.6% in tests 149-155. From 140 to 220 s they came every two seconds:
  the GPU profile's probe frames (recordings 138-178 and 184-224 s), made
  heavier by test 156's layer list, which decoded every texture a probe frame
  drew, on the drawing thread (the reviewer had said so). Outside the
  recordings, single events: loading, the save list (334 ms, 6.4 s before test
  153), a font glyph, slow disc reads. The audio: at 233 s the mixer thread
  blocked 1.6 s in sceAudioOutput2OutputBlocking during a 1,519 KiB disc read
  that took 1,420 ms; test 155 had such reads (1,500 ms) and two such audio
  stops; test 158 changed nothing in reading (Windows branches only, compiled
  the same). None of the macros test 158 took for undefined is defined by the
  Vita build (port-src, vita.cmake, the compat header).
- **The layer list's answer**: in the 40 probe frames, 10-12 draws a frame over
  the whole target, at most one both one flat colour and without a depth test,
  never two in a row: the flashes (screen#4) read drawn buffers. No folding.
- **The list out** (`ProbeDraw::pixels`, `colour_spread`, `alpha_spread`,
  `vertex_same`, `probe_texture_spread`, the report): probe frames as before
  test 156.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests; the format check. Not built with VitaSDK, not run.

## Test 158 (renderer)

Test 157's crash; a check against it. Made on test 157.

- **What test 157 did**: stopped as "Record GPU profile" made its first
  probe frame (82.68 s, the log's last lines that frame's report): the core
  dump a data abort on a renderer thread, its PC and LR beside test 141's in
  the C library's printf. Test 156's whole-target layer line printed a draw's
  number with %zu, which the Vita's newlib does not take: every argument after
  it read a place off, a later %s a number taken for a string's address. Test
  141's crash, from the same mistake; test 142's fix and its comment did not
  stop new code making it.
- **%u** (the draw's number cast to unsigned).
- **tools/vita_format_check.py**: every source the Vita build compiles
  (PortableKit's host/, src/ and include/, and port-src/; not tests/ and
  tools/, which run on a PC) scanned for a printf conversion with z, j or t;
  it fails on one (it catches test 157's line, and one planted in src/, which
  a first version, scanning host/ and port-src/ only, did not look in). It finds test 157's line in test
  157's renderer, and found six more in sources the Vita build compiles:
  gpu/soft_raster.cpp's frame dump and kernel/load_trace.cpp's trace line
  (debug output: %u, and %llu for the byte counts, each value cast; both
  compile with -Wformat=2). Test 142 had passed them over as not run on the
  Vita. Part of every build's checks from now.
- **The desktop code out** (the user): 132 files and about 106,000 lines of
  code (219,208 to 113,243), worked out from what the Vita build compiles, not
  by name:
  - **Branches**: in PortableKit's own code and the port's (third-party code
    untouched), every #if decided by a macro the Vita build never defines
    (PORTABLEKIT_HAS_RENDERER, PORTABLEKIT_HAS_SDL, PORTABLEKIT_HAS_SDL_AUDIO,
    PORTABLEKIT_ANDROID_APP, __ANDROID__, ANDROID, _WIN32, _WIN64, _MSC_VER,
    __MINGW32__, __APPLE__) resolved, a condition with another macro left as
    it was unless decided either way: 60 files.
  - **Kept for the tools** (the reviewer): psp_recomp and the analyzer, to be
    shipped built for Windows and macOS, include src/ and include/;
    allegrex_context.hpp, runtime.hpp, corpus_abi.hpp and guest_memory.hpp
    keep their _MSC_VER forced-inline forms and src/runtime.cpp its _WIN32
    export, so Microsoft's compiler still builds the tools (GCC and Clang,
    MinGW-w64 too, never needed them). The Vita build does not see them.
  - **Files**: with those branches gone, every file under host/ and
    third_party/ not reached by include from what the Vita build compiles
    (host/main.cpp, PORTABLEKIT_HOST_SOURCES, vita.cmake's five, the keys
    file, src/), the tools and the tests kept: the Vulkan renderer and its
    shaders, texture packs, frame interpolation and pacing, the present queue,
    the desktop interface (host/ui/), Dear ImGui, motion and Steam Deck input,
    Android's platform files, xxhash, stb_image_write; with them apps/ (the
    desktop launcher), packaging/ (Android, Linux, macOS), and the tests of
    removed code (interpolation, present queue, render, texture pack,
    response file, keys file). host/camera_probe.cpp's unused include of the
    Vulkan renderer's header out.
  - **CMake**: PORTABLEKIT_RENDERER_SOURCES and the PORTABLEKIT_RENDERER and
    PORTABLEKIT_ANDROID_APP options out; every if/elseif decided by MSVC,
    WIN32, MINGW, APPLE, ANDROID or those resolved (the renderer's block, the
    Android app's, Windows' sockets and DLL copies, MSVC's and MinGW's
    options); the removed tests' blocks out. build.sh no longer passes
    PORTABLEKIT_RENDERER. docs/environment.md written again from the code.
  - **Checked**: the 118 sources the Vita build compiles (and the tools' and
    the port's) give the same errors against the stand-in headers as before,
    file by file, and the 7 that stop on a header these lack, given empty ones,
    the same errors line by line; every host test passes, linked against the
    runtime built from the changed sources; every path a CMake file names
    exists (crypto_keys_builtin.cpp, absent before too, only under EXISTS);
    if/endif, foreach and function balanced; no file left includes one
    removed. The branch resolvers were checked on 12 cases each first. Not
    configured with CMake here (none in this environment).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests; the format check. Not built with VitaSDK, not run.

## Test 157 (renderer)

A switch for cutting effects; the PC renderer's alpha test. Made on test 156.

- **The review of test 156**: its layer list right (spreads per texture per
  probe frame, vertex colours compared for CPU-vertex draws only, repeats
  keeping the last full draw's spread, the temporary strings safe); its
  decoding on the drawing thread makes probe frames slower there, so the
  drawing thread's own times in a recording are not to be read. Folding a
  row of layers: each changes a pixel as k x old + c, and a row is one such
  change, but one draw has it only when k is one value for red, green and
  blue or one of GXM's blend factors (it has no constant blend colour): a
  row's blends are to be checked before any folding. In test 155's heaviest
  frame the three full-screen quads would save about two passes, 1.5-2 ms of
  45-47.
- **"Cut effects to what they draw"** (Engine settings, on at every start;
  `set_trim_effects`): off, effect quads are drawn whole, read at each draw.
  A texture's rectangles are now worked out whatever the switch says
  (`box_wanted`), so turning it on again cuts at once.
- **The PC renderer's alpha test** (vulkan_renderer.cpp, shaders/ge.frag; the
  reviewer): the GE's functions are 0 never, 1 always. The pipeline key took 0
  for no test (a "never" draw drawn whole) and the shader 1 for "never" (an
  "always" draw with the test on dropped). Now the key tests every function
  but "always", and the shader discards for 0; a draw without a test, or in
  clear mode, is given 1, so a shader that tests every draw
  (NO_ALPHA_VARIANTS) passes it. The renderer's own alpha-to-stencil pass
  (function 3 under a mask) is as before. Not compiled here (no Vulkan
  headers in this environment): the edits read back.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 156 (renderer)

The GPU profile's whole-target layers; the settled switches off the Settings
page. Made on test 155.

- **What test 155 showed** (its log had no "never" alpha test): effect quads
  cut on every path: up to 58 a frame, 105,000-149,000 pixels a frame left
  out; the quads still without rectangles all drawn buffers. GPU windows: the
  off-screen effect buffers 2.3-4.6 ms a frame, the screen 20-44; at the
  heaviest (162-172 s, 21-22 fps, the GPU 40-50 ms) one screen scene,
  screen#4, 24-27 ms of a 45-47 ms frame: 14.5 million pixels at 1.6-1.8 ns,
  its largest draws full-screen quads (three, 1.57 million together, no depth
  test) and 446-vertex meshes over the whole screen (depth-tested), with the
  HUD in the same scene. One effect drawn at 1x would still be laid back over
  the full-size picture at full size: no gain alone. Several flat layers in a
  row (one colour, no depth test) could be one draw.
- **The layer list** (`ProbeDraw::pixels`, `colour_spread`, `alpha_spread`,
  `vertex_same`; `probe_texture_spread`; the probe report): each probe frame,
  after its batches, every draw over 90% or more of its target, in the order
  drawn: its scene, pixels, blend, depth test, texture (its texels' spread of
  colour, the largest of red's, green's and blue's, and of alpha's: decoded
  once a texture a probe frame), and whether its vertex colours are all the
  same (CPU-vertex draws); then how many are one flat colour, how many have no
  depth test, how many both (could be folded) and how many of those come two
  or more in a row.
- **Off the Settings page, their ways fixed**: "16-bit textures as they are",
  "EX Revenge in one pass", "Merge model list draws", "Keep model vertices in
  GPU memory" (on); "Compiler shadow check" (off; its host test still turns
  it on). The page keeps "4x anti-aliasing", "Cross confirms" and the
  benchmark marks.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 155 (renderer)

The alpha test "never". Made on test 154.

- **Why** (the reviewer): the GE's alpha functions are 0 never, 1 always,
  2-7 compared. draw_prep.cpp kept both 0 and 1 as 0, "no test": "always"
  rightly (it needs none), "never" wrongly: such a draw was drawn whole, where
  the PSP draws nothing of it. And trim_quad's `zero_discarded` counted a
  kept function 1 as dropping alpha 0, which no draw could have.
- **Kept and left out** (draw_prep.cpp; draw_prep.hpp's field as its comment
  had it, 1 "never"): "never" kept as 1; the submit path leaves such a draw out
  once it is prepared (counted with the draws left out; said once), before any
  program, scene or batch: on the PSP it changes no pixel, colour, depth or
  stencil, all after the alpha test. The shaders' ALPHA_FUNCTION 1 (discard
  all) and the software rasterizer's case 1 (no pass) stay as they were, now
  of a value that can come.
- **trim_quad**: function 1 out of `zero_discarded`.
- **A test**: tests/draw_prep_alpha_tests.cpp: each GE function with the test
  on, off and in clear mode, kept as 1 for "never", 0 for "always", off and
  clear mode, 2-7 otherwise; the draw preparation before this test fails it
  ("never" kept as 0).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 154 (renderer)

Rectangles for effect textures on every path. Made on test 153.

- **Why** (the reviewer, from the "effects" line): 72-77 quads a frame in
  heavy fights left whole for "no rectangles (texture over 128)". The label
  was stale (the limit has been 256 since test 111), and it counted every
  quad whose texture had no rectangles: only the palette-widened path (up to
  256), the 8888-copied path and the decode path worked them out; paletted
  textures kept paletted on the GPU (the usual path for effects: their
  indices go straight to video memory) and 16-bit textures as they are (tests
  150-152) had none. (A coarser grid, as suggested, would not make it
  cheaper: whether a cell holds a texel with alpha still takes every texel.)
- **Every path** (`texture_for`'s `box_wanted`, decode_paletted's
  `boxes_into`; texture_decode.cpp's `paletted_boxes`, `copy_rows16`'s
  rectangles): a paletted texture's from its indices and palette (each entry
  flagged once, before its transparent entries are recoloured), kept paletted
  or widened (which now decodes straight into video memory, without test
  111's copy through ordinary memory); a 16-bit one's from its texels as they
  are copied (from the game's memory: never read back from video memory, nor
  now its rows' padding); up to 1024 texels a side (`contributing_boxes`
  too); not for a texture whose texels changed three times or more (EX
  mode's noise: not scanned each frame).
- **Why still none** (`Texture::box_why`, the "effects" line): a drawn
  buffer, over 1024, rewritten often, other.
- **A test**: tests/texture_decode_tests.cpp, for 192 textures (16-bit in
  each format in rows of 480 and of 512; 4- and 8-bit paletted), transparent
  outside a rectangle with colourless texels inside: the rectangles from
  copy_rows16 and paletted_boxes are those of decode_texture's texels; a
  palette flagged without alpha, or a 16-bit texel's colour not looked at,
  fails it.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 153 (save data)

The replay list with half the calls to the memory card. Made on test 152.

- **What test 152 showed**: EX mode's noise texture 0x095CD140 "16-bit
  copied", 0.68 ms a frame (from 9.1 decoding and 2.3 copying); the EX
  Burst's start fixed (the user). The replay menu, opened the first time, stood
  6.4 s in sceUtilitySavedataInitStart: "list of 64 names (21 saves) read in
  6315.86 ms", about 300 ms a save, the card busy with the game's disc reads
  just before (778 KiB in 723 ms).
- **Two calls to the card a save, not four** (hle_savedata.cpp,
  `request_slots`): a save is a folder the listing (one call for all) has
  whose PARAM.SFO reads back (savedata::save_exists asked whether the folder
  is a directory and PARAM.SFO a file, then it was read); its date as before.
  Checked on a PC against save_exists for a save, a folder without
  PARAM.SFO, no folder, a file named as a save and a PARAM.SFO that is a
  folder: the same; a PARAM.SFO of no bytes, a save before (with no title,
  "broken" when loaded), is none now (a PSP writes none such).
- **The log line** gives the time in the folder's listing, the PARAM.SFO
  reads and the dates.
- Checked: hle_savedata.cpp compiles for the Vita (stand-in SDK headers) and
  for a PC; the host tests. Not built with VitaSDK, not run.

## Test 152 (renderer)

The 16-bit path for textures wider than their rows. Made on test 151.

- **What test 151 showed**: "slightly better"; EX Burst's start still at
  13-14 fps with a hitch: the drawing thread's textures 10.9-16 ms a frame
  (78 s, 123 s), the noise texture 0x095CD140 decoded 76 times in 5 s (9.1 ms a
  frame) and copied (2.3 ms), never on the 16-bit path: no "16-bit copied"
  anywhere in the log, and "edges 0.00 ms" (its edges were not bled: test
  151's rule was for a cause it did not have). It is 512 texels wide in rows of
  480 (a buffer the screen's width), and tests 150-151 took a 16-bit texture
  only with rows at least as wide as it, giving up without a word.
- **Rows narrower than the texture** (`copy_rows16`, texture_decode.cpp, used
  by `texture_for`): each row starts `buffer_width` texels after the last and
  reads its width on into the next, as decode_texture and the PSP read it; it
  reads the buffer (`buffer_width` x height texels) and no further, a texel
  past its end opaque black as decode_texture gives it. Test 151's rule (a
  texture rewritten often takes the path despite bled edges) stays.
- **Said, not silent**: a 16-bit texture that would take the path but whose
  memory is not one run is said in the log (four at most).
- **A test**: tests/texture_decode_tests.cpp copies a 512 x 512 texture of
  random texels in rows of 480 and of 512, each 16-bit format, and reads each
  copied texel as the GPU reads its format: the colour decode_texture gives,
  every texel (a copy stepping rows by the width fails it; the first version,
  reading past the buffer's end on the last row, differed in 31 texels there).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 151 (renderer)

Textures the game rewrites often take the 16-bit path. Made on test 150.

- **What test 150 showed**: the pictures: three 256 x 256 8-bit palette
  character textures (faces, hair, clothes: rewritten ten times in the run)
  and 0x095CD140, 512 x 512 5551, noise in fine bands with its upper half
  transparent: drawn anew by the game each frame as EX mode begins and through
  EX Burst. It stayed on the decode path ("decoded", up to 77 decodes in 5 s,
  9.25 ms a frame): its draw filters it and blends or tests by alpha, so it
  wants transparent texels given their neighbours' colour (`bleed`), which the
  16-bit path does not do.
- **The 16-bit path with bled edges for a texture rewritten often**
  (`State::Known::changes`, `texture_for`): each place counts the decodes for
  its texels changed; from the third, its texture takes the 16-bit path even
  when its draw wants bled edges (in noise each texel's colour is chance).
  Others keep their bled edges.
- **The pictures taken out** (test 150's snapshot, gpu/bmp_write.hpp and its
  test): done with.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 150 (renderer)

16-bit textures used as they are. Made on test 149.

- **What test 149 showed**: the third display buffer and the copy-free
  pass took EX Revenge from 20 fps to 27-29 (GPU busy 32-36 ms a frame
  against 50, no waiting for a display buffer; a normal fight 29-30, GPU
  29-33 ms). Its slow stretch (126-129 s, 15.6-19 fps, the game waiting 23-26
  ms a frame on the renderer) was the drawing thread's textures, 12.1 ms a
  frame: texture 0x095CD140, 512 x 512 5551 in main memory, decoded 65 times in
  5 s (61 for texels changed), 7.7 ms a frame, and copied 1.9 ms (as in
  Replay19 in tests 135-136).
- **16-bit textures as they are** (`texture_for`, beside the 8888-copied
  path; Engine settings, "16-bit textures as they are"): a 5650, 5551 or 4444
  texture in rows (not swizzled, no bled edges), up to 1024 x 1024, has its
  rows copied into video memory and is read by the GPU as U5U6U5_BGR,
  U1U5U5U5_ABGR or U4U4U4U4_ABGR (the PSP's layouts bit for bit: red in the
  low bits, alpha in the high). Opaque when 5650, or every alpha full; its
  quads are not cut to what it adds (no boxes). Refused by the GPU, it is
  decoded as before. The cost report's path "16-bit copied".
- **A test**: tests/texture_decode_tests.cpp reads every 16-bit value as the
  three GPU formats and checks it against decode_texture (within 1/255); a
  copy with red and blue swapped fails it.
- **A picture of a texture the game rewrites often** (`texture_for`,
  gpu/bmp_write.hpp): the tenth time a texture is decoded again for its texels
  changed, it is saved once as a BMP with its alpha, up to four textures a
  run, to ux0:data/D012/texture_<address>_<width>x<height>_format<n>.bmp: to
  see what 0x095CD140 is (it is rewritten as EX mode begins and through an EX
  Burst, not through EX Revenge). tests/bmp_write_tests.cpp checks the
  header and the texels' order; a picture from it read back on a PC by an
  independent reader gave its colours, alpha and orientation.
- **frag_exr3_v1.gxp**, built on the Vita in test 149, in
  vita/shaders_embedded.
- Checked: the Vita files compile against stand-in SDK headers (the three
  formats added to them as the SDK names them); the host tests. Not built with
  VitaSDK, not run.

## Test 149 (renderer)

EX Revenge's pass with no copy; a third display buffer; the GPU profile
without the wait for one. Made on test 148.

- **Why** (the reviewer, from test 147's log): a screen's first scene begins
  with its display buffer's sync object (`begin_scene`), so the GPU cannot
  draw into a buffer until it is off the screen; with two buffers and the flip
  at the next vblank (`display_callback`), a frame needing a little over 33.3
  ms took three vblanks, 50 ms: EX Revenge at exactly 20.0 fps for long
  stretches, EX Burst at 18-20. The GPU profile timed a scene from the later of
  the scene before's end and its own submission, so that wait was counted as
  the first screen scene's drawing: EX Burst's backdrop seemed to cost 12.5 ns
  a pixel (about 11 ms of its 26 is drawing at a normal fight's rate), and
  test 111's screen#1 at 9 ms in one frame and 26 in another with the same
  work. (A switch leaving out faint alpha tests, built on that reading for
  this test before it was run, was taken out again.)
- **EX Revenge's pass from the screen itself** (`exr_filter`): test 148's
  log (no GPU profile) had 3 copies a frame and 6 screen scenes in EX
  Revenge, against 2 and 5 in tests 146-147: its pass drew from a copy of the
  screen, a scene of its own. The pass reads each pixel where it writes it, a
  texel a pixel, point-sampled; the GPU writes a tile out only once it is
  done, so a tile reads its own pixels as the scene before left them and none
  reads where another writes: it now reads the screen's memory in the scene
  that draws over it, after the screen's scene ends where the effect begins
  (a split the effect makes anyway). No copy of its own.
- **Three display buffers** (`kDisplayBuffers`): the base, stride and format
  arrays given three entries each; the back buffer wraps by
  `State::display_count`, which is two when the third (4 MiB of video memory,
  1,024 rows) finds no room (said in the log). The display queue's pending
  count stays two. Reads of the picture shown before still find it as
  `s.front` (the last picture finished).
- **The GPU profile** (`g_display_freed_us`, `SceneRecord::display`): the
  display callback notes when each buffer is freed (the vblank putting the
  next picture on the screen); a screen scene's time begins no earlier than
  that, and the wait is counted on its own in the [gpu] lines ("waiting for a
  display buffer").
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 148 (renderer)

EX Revenge's pass straight over the screen. Made on test 147.

- **What test 147's GPU profile showed** (probe medians against a normal
  fight's): EX Revenge 50.5 ms of GPU a frame against 33.9; of its extra 16,
  the pass's two scenes on the effect's buffer 7.4 ms (0.28 million pixels
  each: the scenes, not the filtering), a second copy 2.1 ms, the screen
  split after them 3.6 ms more, the effect layers about 1.7 ms more. EX Burst
  50.0: its backdrop scene (a clear and three full-screen meshes, blended,
  alpha-tested, fogged) 26.1 ms against 17.5, 12.5 ns a pixel against 5.3.
  Multisampling is not a part of it: it is off in any frame whose screen is
  split into scenes that keep depth (test 113), every battle frame.
- **The pass over the screen** (`exr_filter`): where the effect begins, the
  screen as drawn so far is copied (feedback_copy: its scene ends there) and
  the pass draws from the copy over the whole screen as the first draw of the
  screen's next scene, which the game's draws (the HUD) go on in. Its program
  is patched for the screen's multisampling as it is at each pass; after it,
  the fragment program, cull, depth and clip it set are marked unknown for the
  next draw, and the screen counts as drawn over since its copy. For the rest
  of the frame every draw into the effect's buffer or reading it is left out,
  the game's laying it over the screen included.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 147 (renderer)

EX Revenge's own pass cheaper. Made on test 146.

- **What test 146's GPU profile showed** (an EX Revenge and an EX Burst,
  against a normal fight): the GPU 34.4 ms a frame in a normal fight, 50.1
  in EX Revenge, 43.8-46.2 in EX Burst. EX Revenge: the renderer's own pass
  4.9 ms (the effect buffer's scene with no counted draws), a second buffer
  copy 3.2 ms, the first screen scene 19.3 ms against 12.9 (5.5 ns a pixel
  against 3.1). EX Burst: its first screen scene, a clear and three 3D meshes
  of 1,200-1,488 vertices each over the whole screen (blended, alpha-tested,
  fogged, colour doubled, a 128 x 128 4-bit palette texture: its backdrop),
  11-28 ms, 6-13 ns a pixel; the rest of its frame as a normal one's. Test
  146's skipped 3D draws into the effect's buffer: about 45-50 a frame fewer,
  the frame rate the same.
- **The pass as plain arithmetic** (`kExRevengeSource`, frag_exr3):
  1 - (red + green + blue) at most 1, times 1.506, at most white, in place of
  the 5-bit steps rebuilt with floors and divisions. Checked on a PC against
  the game's palette chain for all 32,768 PSP colours: at most 2 of 255 apart,
  0.15 on average. frag_exr2 out of vita/shaders_embedded (no longer used).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 146 (renderer)

EX Revenge without the model pass it throws away. Made on test 145.

- **What test 145 showed**: its light pass looked no different from the game's
  effect, and nothing went wrong as it started or ended; EX Revenge at 20.0-
  20.1 fps (the flip waiting 15-21 ms) against 19.3 with the game's effect in
  test 143 (23 ms), a normal fight about 23.
- **The 3D draws into the effect's buffer left out** while EX Revenge goes
  on: in a frame after one with the pass, a 3D draw into the effect's buffer
  (about 40 a frame before the effect's first draw, which paints over the
  buffer whole) is left out. Counted with the "EX Revenge" line's draws left
  out. If EX Revenge ended, that buffer misses its 3D draws for one frame.
- **frag_exr2_v1.gxp**, built on the Vita in test 145, in
  vita/shaders_embedded.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 145 (renderer)

EX Revenge's own pass made light. Made on test 144.

- **What test 144 showed**: its pass made EX Revenge slower: 8.6 fps with it
  every frame, the flip waiting 93.6 ms on the GPU (about 23 with the game's
  own effect). It sampled the screen 14 times a pixel for the two blurs, each
  sample redoing the brightness, over 522,240 pixels. The slow-frame effect
  log fired at 70 s on an ordinary fight (166 HUD pieces a frame from one
  texture), not on an EX Burst.
- **One sample a pixel** (`kExRevengeSource`, now frag_exr2): the brightness
  and inversion exactly as the game's palettes make them (checked on a PC for
  all 32,768 PSP colours: none different), then times 1.506, at most white:
  the game takes a quarter of a half-size blur off and adds an eighth-size
  glow of what is left, which where the picture is even comes to
  1 - 0.247 + 0.753 of it. Left out: the soft halo at edges. A new name, as
  programs are cached by name and the Vita has test 144's under frag_exr.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 144 (renderer)

EX Revenge in one pass of the renderer's own. Made on test 143.

- **What test 143 showed**: the halves alike. EX Revenge at 19.3 fps, the GPU
  the limit (the flip waiting 23 ms), 1.5 copies and 5 screen + 7 off-screen
  scenes a frame; EX Burst at 20-21 fps, the GPU waited on 10-27 ms and the
  drawing thread at 40-46 ms (no palette read: not the same effect).
- **EX Revenge's own pass** (`exr_filter`, `kExRevengeSource`, frag_exr; the
  trigger and the skips in the submit path; Engine settings, "EX Revenge in
  one pass"): at the effect's first draw (its buffer reading the screen's red
  through a palette), one pass reads the screen as drawn so far and writes the
  effect's picture into the effect's buffer, in a scene of the buffer's own:
  per pixel, its red + green + blue through the game's ramps (i * 255 / 31 of
  each 5-bit channel), at most 255, kept in 5 bits, inverted through the
  game's second palette; less a quarter (0x3F) of a 2-pixel blur of that (4
  taps); plus a glow of it, a 3 x 3 spread 8 PSP pixels apart, times 0.753 (the
  grey left after the taking off). For the rest of the frame every draw into
  that buffer, and every draw reading it but the first laying it over the
  screen, is left out (the effect's lookups, inversion, half-size blur,
  darkening, small copy and glow); the HUD after is drawn as before. Off, the
  game's effect as in test 143. An "EX Revenge" line counts the passes and the
  draws left out for them.
- **The effect-draw log for slow frames too**: once a run, after three battle
  frames in a row over 45 ms (and over 300 draws), the next two frames' 2D
  draws, draws into other buffers and reads of drawn buffers (EX Burst).
- **The palette lookups' programs** frag_70309_v1.gxp and frag_7030F_v1.gxp
  in vita/shaders_embedded.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 143 (renderer)

EX Revenge's halves alike: a fresh copy for a draw reading its own buffer.
Made on test 142.

- **What test 142's log showed** (no crash; two frames of EX Revenge's draws):
  draws 1-41 draw into an off-screen buffer (0x040CC000); 42-44 read the
  screen through palettes by its red, green and blue (5551: shifts 0, 5, 10,
  mask 0x1F) into that buffer, the second and third added (a fixed
  destination of 0xFFFFFF): the picture's brightness in the buffer's red; 45
  reads the buffer from itself through a palette from white down to black:
  inverted grey; 46 lays that over the screen; 47-50 shrink the buffer to half
  from itself in four 60-pixel strips; 51-54 take a quarter of the half-size
  picture off the screen (reverse subtraction, fixed 0x3F3F3F) in four
  120-pixel strips; 55-60 a 60 x 34 copy of the screen added back (a glow);
  the HUD after. A draw reading the buffer it draws into read either the
  buffer directly (what it reads apart from what its scene wrote) or the
  frame's one copy of it, made at the first such draw (45, before the
  inversion): strips 47-48 read the copy (the picture before the inversion:
  the half that kept colour), 49-50 the buffer directly (after it: the grey
  half).
- **A fresh copy when it is out of date** (`State::feedback_dirty`,
  `feedback_copy`'s read area): what is drawn into a copied buffer after its
  copy is kept; a draw that reads there (or whose read area is unknown, when
  anything was) gets a fresh copy. EX Revenge: copies at 45 and 47 (47's
  strip overlaps 45's write), 48 reads apart from 47's strip and keeps it,
  49-50 read directly as before. A draw into the screen counts the whole
  screen as written.
- **The palette lookups' programs** frag_6030F_v1.gxp and frag_60309_v1.gxp,
  built on the Vita in test 142, in vita/shaders_embedded.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 142 (renderer)

Test 141's crash. Made on test 141.

- **What test 141 did**: the game stopped at the first EX Revenge, right
  after the first three palette reads. The core dump: a data abort on one of
  the renderer's threads (a 1 MiB stack), PC at offset 0x131C5E4 of
  D012Native's code, LR at 0x131FB8E, r0 0xFFFFFFF8; addr2line on the build's
  ELF: strlen, called from _svfprintf_r. The effect-draw log line printed its
  vertex count with %zu, which the Vita's newlib does not take: each argument
  after it was read one place off, and a later %s took a number as a string.
  (The dump's stack segment lay past the end of its file: the dump was cut off,
  .tmp.)
- **The fix**: %u, the count cast to unsigned. No %zu is left in the renderer,
  texture decoder, list reader or pipe (it stays in debug traces that do not
  run on the Vita); the printf lines added since test 136 checked argument by
  argument.
- Checked: the Vita files compile against stand-in SDK headers, with
  -Wformat=2; the host tests. Not built with VitaSDK, not run.

## Test 141 (renderer)

EX Revenge's draws logged. Made on test 140.

- **What test 140 showed**: the filter drawn, from the palette lookups (3.44 a
  frame); but the picture's left half kept some colour (cyan, an explosion
  orange) and the right half went grey, split at the middle. The first EX
  Revenge stopped the game 7.8 s: its programs were built on the drawing
  thread (once: cached in ux0:data/D012/shaders after). 15 fps during the
  effect (the drawing thread 55-61 ms a frame, the flip waiting 30 ms on the
  GPU); 300-685 ms pauses in the game's ATRAC decoding after it (the music,
  not the renderer).
- **The effect-draw log** (`g_effect_log_frames`, `g_palette_this_frame`):
  once a run, the two frames after the first with a palette read: each 2D
  draw, each into another buffer than the screen, each reading a drawn buffer,
  with its buffer (address, format, stride), rectangle and vertices, texture
  (address, size, format, palette shift and mask), blend (factors, equation,
  fixed colours) and whether it is a palette read; a palette read's entries
  too (as many as its mask reaches, at most 64): with the draws' blends, what
  the effect computes, for a filter of the renderer's own in its place (one
  pass over the screen at its size, the game's draws skipped while the
  lookups say EX Revenge is on).
- Not done yet (the reviewer's "later"): building programs on another thread
  than the drawing thread; shipping the palette lookups' programs once they
  come from the Vita does away with the stop.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 140 (renderer)

EX Revenge's palette lookups used. Made on test 139.

- **What test 139 showed**: the stage drawn, the EX Revenge filter not; 3.17-
  4.00 palette reads a frame; 15-20 fps during the effect (from 30), the flip
  waiting 22-23 ms on the GPU, the effect adding a screen scene and two
  off-screen ones a frame. The draws were unfiltered because the submit path
  made the program's key before `render_texture`, where test 139 decided a
  draw was a palette read: each got the ordinary textured program (no lookup,
  no palette bound), which draws the picture back as it is. The frame rate
  is mostly the effect's own drawing (its 512x512 buffer is 1,024 x 1,024 at
  the renderer's scale, filled several times a frame), not the lookups.
- **Decided before the key** (the submit path, after the read's source is
  known): `palette_prepare` there; `render_texture` uses what it prepared.
- **A guard**: a palette read reaching the GPU with a program without the
  lookup is said in the log (once), as test 139's bug would have been.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 139 (renderer)

Test 138's palette reads let through. Made on test 138.

- **What test 138 did**: its palette-read draws ran (3.79 a frame in EX
  Revenge) but every one was left out (4.8 draws a frame left out against
  about 1): `render_texture` set the texture format to 8888 for the lookup and
  then checked it against the buffer's, 4 bytes a pixel against 5551's 2
  ("texture format 3, buffer 1 ... left out"). The stage was black again.
- **The fix** (the reviewer's, as found here too): a palette read skips that
  check: a 16-bit index a pixel is the 16-bit buffer's own size, and its
  program reads the renderer's own 32-bit surface. The decision is now
  `render_read_size_ok` in gxm_geometry.hpp, and tests/gxm_geometry_tests.cpp
  checks it (a palette read of each 16-bit buffer allowed, of an 8888 one not;
  8888 from 5551 and a palette format not read as one refused; same-size reads
  allowed). The `texture_format = 3` the palette read set is gone (nothing
  below the check used it).
- **An honest count**: a palette read is counted, and its first few said,
  when `render_texture` has its texture, not when `palette_prepare` readies it
  (test 138 logged 3.79 palette reads a frame while drawing none).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 138 (renderer)

EX Revenge's palette reads inside the effect's own draws. Made on test 137.

- **What test 137 showed**: the stage came back. The effect reads the drawn
  5551 picture four times a frame through palettes: shift 0, 5 and 10 with a
  mask of 0x1F (red, green, blue) and shift 0 again. Test 137 converted the
  whole picture in a GPU pass for each, into one shared image, each pass
  breaking the screen's scene (stored and loaded again): about 80 ms a frame,
  12 fps; and the picture's right half came out grey, the left with a cyan
  cast, split at the middle.
- **The lookup in the draw's program** (`kFragmentSource` under
  PALETTE_READ and BUFFER_FORMAT, key bits 17-19; `palette_prepare`,
  `g_palette_draw`, `Batch::palette`): the draw reads the drawn pixels as they
  are (as 8888, point-sampled: filtered, indices would mix) and its program
  turns each back into the GE's 16-bit value, selects and looks it up in the
  palette (bound on the second texture unit, from a fresh slot of 64; the
  selection as uClut), in float. A palette read draws as a batch of its own.
  No extra pass, scene or image: the pass, its program (frag_pal0-2) and its
  image are gone. Its programs are built on the Vita the first time.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests; the lookup's arithmetic is test 137's (85.8 million selections
  against the GE's). Not built with VitaSDK, not run.

## Test 137 (renderer)

A drawn buffer read as a 16-bit palette texture: EX Revenge's stage. Made on
test 136.

- **What test 136 showed**: the costliest decode in Replay19's slow stretches
  was a 512x512 5551 texture in main memory (0x095CD140) whose texels change
  nearly every frame, about 10 ms a frame, 68 ns a texel; the orb on the map
  and the lightning in Replay17 are the GPU (the flip waiting about 25 ms, an
  extra screen scene). And during EX Revenge the stage went black: "a draw
  reads a drawn buffer in a format it was not drawn in (texture format 6,
  buffer 1): left out". With merging and resident vertices both off it stayed
  black: not a regression, a thing the GXM renderer never did (the desktop
  renderer does it, shaders/fb_clut.frag).
- **The palette read** (`palette_read`, `palette_read_variant`,
  `kPaletteReadSource`, `palette_entry`): a drawn 5650, 5551 or 4444 buffer
  read as a 16-bit palette texture is converted first, in a scene of its own
  (the copy's), into an image as large as the buffer: each pixel turned back
  into the 16-bit value the GE keeps (each channel's top bits), shifted,
  masked and started as the palette format says, and looked up in the
  palette's 512 entries (decoded as the texture decoder widens them, a fresh
  slot of 64 each pass); the draw then reads that image as an 8888 buffer.
  Done for a mask of low bits and a start that shares no bit with it (the
  whole-picture recolourings); another selection is left out and said. The
  same read again in the frame, nothing drawn since, reuses the image. A
  "palette reads" line counts the passes. Its program, frag_pal0-2, is built
  on the Vita the first time and cached.
- **Each case said once, not once a run**: a draw left out for reading a
  drawn buffer in another format is said once for each pair of formats (with
  the palette format, shift and mask), and a selection the pass does not do
  once for each selection: each stage's EX Revenge may set its own, and one
  session across stages shows every case still left out.
- **Checked on a PC**: the program's float steps against the GE's integer
  selection ((value >> shift) & mask) | start, for every 16-bit value (in
  steps of 7) of each buffer format held as the renderer's 8-bit channels, and
  every selection taken: 85.8 million, none different.
- **The shaders from the Vita**: frag_10031_v1.gxp added to
  vita/shaders_embedded (the other 92 of shaders.zip were there already).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 136 (renderer)

A faster texture decoder, and the costliest decodes named. Made on test 135.

- **What test 135 showed** (444 MHz, one session): merging a model list's
  draws took Replay19 from 21.05 fps (test 134) to about 25-26, 2 seconds
  under 17 instead of 14, the drawing thread 44.7 ms a frame to 27.8 (about
  4,900 list draws a frame handed on as 120-270); the map, standing, 22.86 fps
  with it off and 24.32-24.37 on; Replay17 about half a frame a second more
  (the game's own code and the GPU set its pace). The compiler shadow check,
  on in parts: every checked call replayed exactly. The slow stretches
  (summons, lightning, EX bursts): in Replay19 the drawing thread's texture
  work 12.5 ms a frame against 1.3 (a 512x512 texture whose contents keep
  changing, decoded about every second frame, 7-9 ms of decoding and 2.3-2.8
  of copying); in Replay17 waits at the flip, 13.9 ms against 5.0: the GPU.
- **The decoder** (texture_decode.cpp): a swizzled texture unswizzled straight
  from the game's memory into place (`unswizzle_from`; it was copied in,
  copied again and copied back); the output not filled first where every
  texel is written (every format decode_texels widens, when a row holds the
  width; a 4-bit row with an odd buffer width may not, and is still filled);
  the 5- and 6-bit channels widened by tables made from the same v * 255 / 31
  (and / 63). On a PC, 512x512: 5650 0.81 ms to 0.32, swizzled 8888 0.29 to
  0.11, 4444 0.56 to 0.41, paletted 8-bit 0.29 to 0.25, 4-bit 0.36 to 0.33.
- **The costliest decodes** (`note_decode`, `decode_cost_report`,
  `palette_hash`): each decode's texture (address, size, format, palette
  format, swizzling), its path (kept paletted on the GPU, a 4- or 8-bit
  palette widened into video memory, 8888 copied straight, or
  decode_texture: all four, the reviewer found the first three unreported,
  and a paletted effect texture would have gone unseen), why it was decoded
  (new at its place; its palette changed, the texels perhaps too; or its
  texels changed, the palette not: a palette's hash kept with each texture),
  and time; every report, the two that cost most, with "video memory" for an
  address the GE draws into, decodes by cause, ms a frame and ns a texel.
  Which says which fix applies: a palette upload alone (palette cycling),
  sampling the GE's drawing directly (video memory), or the decode itself.
- **The test** (tests/texture_decode_tests.cpp, in CMake): every 16-bit value
  of each 16-bit format as a 1x1 texture against the original formulas; every
  format, swizzled and linear, at 512x512, 64x32, 48x16 in a 64-wide buffer and
  an odd-width 4-bit 3x8, with each palette format, texel by texel against a
  reference written with the original unswizzling and formulas. Test 135's
  decoder passes the same test, so the two give the same texels.
- Checked: the Vita files compile against stand-in SDK headers; the host tests.
  Not built with VitaSDK, not run.

## Test 135 (renderer)

A model list's draws merged (the compiler's stage 2, its plainest form). Made
on test 134.

- **What test 134 showed** (444 MHz): resident vertices now a gain. Replay17
  23.51 fps, a 43.2 ms frame, against 21.6-22.5 fps and 45-47 ms in seven
  earlier runs at 444 MHz, the game's code the lowest of them (37.4 ms);
  Replay19 in one session 19.06 fps with them off, 21.07 on (the drawing
  thread 50.3 ms a frame against 44.7); the map about 23.2 fps against about
  21.7 before them (route-dependent). The chain found 88-94% of resident
  draws: a model list's draws read consecutive vertices. The GPU probe in
  battle: busy 34-38 ms of a 43 ms frame.
- **Merging** (`GeState::merge_sink`, `pending_`, `flush_pending`; Engine
  settings, "Merge model list draws"): a GPU-vertex, unindexed triangle list
  or strip in a called list waits; the next draw at the same list depth with
  the same state version (bone data moves it), vertex type and stride, whose
  vertices begin where the waiting one's end, joins it, within 65,535
  vertices. The waiting draw becomes an indexed triangle list over all their
  vertices, listed by `triangle_list_fast` as the drawing thread lists them
  (no change to the pipe: indexed GPU-vertex draws already cross it). It is
  handed on before any draw that does not join it, before bone commands (the
  pipe copies a skinned draw's bones at handover), an end, a signal, a finish
  or a transfer, before curved surfaces, and when `execute` returns. A
  "merged draws" line counts the model-list draws a frame and what they went
  as.
- **From the reviewer, before it was run**: `execute` is now a wrapper round
  `execute_list` that hands a waiting draw on when it returns and drops it
  when it throws (test 135 at first flushed it from a destructor, which a
  throwing sink, a full pipe's bad_alloc, would have turned into a
  std::terminate); a merged run is capped at the resident vertices' limit
  (`kMergedRunMaxBytes`, 64 KiB, which gxm_renderer.cpp's kResidentMaxBytes
  now is), so a merged run of static geometry is not copied every frame; a
  port marker hands a waiting draw on first; merging is off at start outside
  the Vita (the desktop renderers seldom got GPU-vertex draws with indices).
- **The test** (tests/merge_draws_tests.cpp, in CMake): three strips in a
  called list and the caller's own draw: two draws, the first a triangle list
  over all 12 vertices whose indices are the three strips' as the drawing
  thread lists them, the second the caller's, after it; merging off: four; a
  bone write between two strips, vertices not going on, or a state change:
  not merged across; a sink that throws: the throw reaches the caller and
  nothing is left waiting; two runs past the resident limit together: not
  merged; a port marker between two strips: after the first, before the
  second.
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the merge test. Not built with VitaSDK, not run.

## Test 134 (renderer)

A lookup a run of draws; a larger table; the first check at two frames. Made
on test 133 (the reviewer's last three points).

- **What test 133 showed** (the reviewer's table, Replay17 and Replay19 at 444
  MHz): the regression gone (Replay19 49.0 ms a frame, test 123 50.9; Replay17
  45.2, test 125 45.0; the reset after every fight; 0.0-0.2 models changed a
  frame) but no gain: "copying vertices" down 4-11 points of the drawing
  thread, "comparing with the batch", where `resident_for` runs, up 6-10, one
  lookup a draw touching a cold slot. Test 132's 3 ms on the game thread did
  not repeat (40.6 ms in Replay17 against 41.1 in test 125). "Full" at 1.5 MiB
  of 4: the table, every draw's range a key, reached its three-quarter cap
  (about 6,000 entries in a fight), and later models went ring-only (up to
  about 200 draws a frame in Replay19).
- **A lookup a run of draws** (`ResidentEntry::next`, `g_chain_slot`,
  `g_chain_end`, `resident_use`): a slot keeps the slot of the draw that
  followed it last time; a draw whose vertices begin where the last resident
  draw's ended (a model list's draws do) tries that slot first, one load from
  a line likely warm; otherwise the table is probed and the link made. The
  "resident vertices" line counts the draws found by the chain.
- **The table**: 16,384 slots of 20 bytes (the vertices' 32-bit address, exact
  on the Vita, their count and stride; the slab and two flags in a byte; the
  frame of the next check in 16 bits), 320 KiB.
- **The first full check two frames after a model is kept** (test 133's was
  two plus 0-31 by its key), then every 16-47 frames by its slot, so the looks
  never fall together.
- Checked: the Vita files compile against stand-in SDK headers; the host tests;
  `resident_for` on its own (a change caught at the first check two frames on,
  then ring-only; three draws in a run, the second and third found by the
  chain the next time; full slabs ring-only and not retried; the reset). Not
  built with VitaSDK, not run.

## Test 133 (renderer)

Resident vertices made cheap enough to pay (the reviewer's three fixes).
Made on test 132.

- **What test 132 showed** (Replay17 and Replay19 at 444 MHz, against tests
  123-125): in Replay17 the frame 44.4 ms against 44.9, the game thread 37.9
  against 40.9 (less copying left it more of the memory bus: the renderer's
  traffic does slow the game's code), but the game waited on the renderer 6.5
  ms against 3.9: on the drawing thread "copying vertices" fell from 4.6% to
  0.5% and "comparing with the batch", where `resident_for` runs, rose from 9%
  to 24% (a growing std::unordered_map, and three sampled reads of cold vertex
  memory a draw); 22 seconds with a frame over 100 ms, all models' full checks
  falling on the same frame every 32 frames. In Replay19 the frame 67.4 ms
  against 50.9: the slabs (never freed: 1,000 KiB after the first fight, full a
  few seconds into Replay19) and about 45 draws a frame whose vertices change
  every frame went, each frame, through a 64 KiB hash, a mismatch, no room and
  the ring, with the time of the last full check never moved on.
- **Changing vertices through the ring** (`ResidentEntry::ring_only`): a model
  whose full check finds it changed, or that found no room, goes through the
  per-frame buffer for the rest of the fight, not looked at again.
- **Everything dropped between fights** (`overlay_generation` in overlays.cpp,
  `resident_reset`): an overlay installed means new models; at the end of the
  next frame (its draws all handed to the GPU), `sceGxmFinish`, then the table
  and the slabs emptied.
- **A cheap lookup**: a flat table of 8,192 slots (256 KiB) found by linear
  probing, one cache line a lookup; no sample at each use; each model's full
  check at its own time, two frames after it is kept (vertices that change
  every frame go ring-only at once) and then every 32, spread over the frames
  by its key.
- Checked: the Vita files compile against stand-in SDK headers, overlays.cpp
  for the desktop too; the host tests; `resident_for` on its own (kept once and
  reused without a hash; a change caught at its first check, then ring-only and
  not looked at again; two strides in a slab; full slabs: ring-only, not
  retried; after a reset, kept again from the slab's start). Not built with
  VitaSDK, not run.

## Test 132 (renderer)

Model vertices kept in GPU memory. Made on test 131.

- **What test 131's check found** (Replay19, Replay17, the map): every checked
  call with a record of the same structure replayed exactly, in all 38
  reports; not compilable 0.4% (lists calling lists). The compiler's model is
  right. Its replay, though, means making the list reader's state patchable
  (a refactor) for a part of the reader's time, and merging a list's draws is
  mostly done already (they go as repeated draws); what the drawing thread
  still spends per draw is chiefly copying vertices (12-14%) and listing
  indices. So this, first.
- **Resident vertices** (`ResidentSlab`, `g_slabs`, `resident_for`,
  `Batch::resident`; Engine settings, "Keep model vertices in GPU memory"): a
  GPU-vertex draw's vertices (up to 64 KiB) are copied once into one of four
  1 MiB slabs of uncached GPU memory, shared by all strides (a model at the
  slab's first multiple of its own stride, so its first vertex is a whole
  number there, within the 65,536 that 16-bit indices reach), and drawn from
  there: its indices number from where they lie, a batch keeps to one slab,
  and nothing is copied into the frame's ring, where it takes no room
  (`ring_vertex_at`, `ring_fits` in gxm_geometry.hpp). A hash of the first,
  middle and last 16 bytes is weighed against the game's at every use, and of
  all of them every 32 frames; changed, they are copied to a new place (the
  GPU may still be drawing from the old). Full slabs: the ring, as before
  (said once). A "resident vertices" line gives the draws, the bytes not
  copied, the uploads and changes, and the slabs' use.
- **Fixed before it was kept** (the reviewer, from the first build's log): the
  room check worked out a joining resident draw's place in the ring from its
  batch's slab pointer, two unrelated blocks, so every resident draw that
  joined a batch was dropped as if the frame were full (about 2,027 a frame:
  the stage and the sky); and each slab held one stride, so the stage's took
  all four and the characters' were never resident.
  tests/gxm_geometry_tests.cpp now checks the room: a resident draw joining a
  resident batch fits, a ring draw joining goes after its batch's vertices,
  one past the end does not fit, a new batch at the next 32-byte boundary.
- **The compiler shadow check off at start again** (its answers are in).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests; `resident_for` on its own (two strides in one slab, each at its place
  with its bytes; copied once and reused; a change caught, to a new place).
  Not built with VitaSDK, not run.

## Test 131 (renderer)

Palette loads and texture flushes compilable; draws' addresses relative to the
call. Made on test 130.

- **What test 130's log showed** (the check on at start; Replay17, Replay19,
  the map): not compilable, by command, over the whole log: texture flush
  6,781 calls, palette load 6,760, call 136 (nested calls 1%). And in Replay19
  (240-262 s) calls mismatching on the draw's own fields alone: up to 11 of 12
  checked draws a frame; elsewhere every checked call replayed exactly.
- **Palette loads and texture flushes are state** (`shadow_blocks`): this
  reader's palette load only notes how many bytes of palette to load (the
  drawing thread reads the palette when it makes the texture) and its texture
  flush does nothing; the command table probes them like the others. (A
  palette load keeps the most bytes loaded so far, so its result can depend on
  the state at the call; the check will show it if so.)
- **Draws' addresses relative to the call** (`ListFrame::entry_vertex` /
  `entry_index` / `entry_base` / `entry_offset`, `vertex_how`, `index_how`,
  `draw_how`): an address is OFFSET_ADDR + BASE + the command's data, and a
  draw moves the vertex (or index) address past what it read. A draw's address
  the list did not set is recorded relative to the address at the call's
  entry; one it set over a BASE or offset it did not set, relative to those;
  a call matches its record when those and how they were set do.
- **The test** adds: a list drawing from its caller's vertex address, called
  with two (exact), and a list with a palette load and a texture flush
  (compilable).
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the shadow test. Not built with VitaSDK, not run.

## Test 130 (renderer)

What makes list calls not compilable. Made on test 129.

- **What test 129's check found** (one call in 251, at 444 MHz): every checked
  call with a record of the same structure replayed exactly, in every report,
  on the map and in Replay17: recording what a list's commands write is right.
  Not compilable: about 2.4 of 10.5 checked calls a frame on the map (23%),
  2.2 of 5 in Replay17 (43%). Calls with a record still rising through each
  run (8-74% on the map, 18-47% in Replay17): with one call in 251 checked, a
  list needs two checks before it has a record to compare.
- **Not compilable, by command** (`ShadowCensus::blocked_by`; a third
  "compiler shadow" line): each not-compilable call counted once for each kind
  of command a replay cannot stand for that it holds (call, jump, conditional
  jump, bounding box, end, signal, finish, origin, bezier, spline, palette
  load, texture flush, transfer).
- **The shadow check on at every start** (`g_shadow_on`), while the compiler
  is being built: at one call in 251 it costs little (a PC's decoding 0.23 ms
  a frame against 0.20 off). The Settings page still turns it off.
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the shadow test (a list calling another: counted as the call's). Not
  built with VitaSDK, not run.

## Test 129 (renderer)

The list census removed; the shadow check records what a list writes. Made on
test 128.

- **What test 128's check found** (one call in 251): on the map 85-97% of
  checked calls with a record of the same structure, 92-95% of those replayed
  exactly; in Replay17 54-82% and 82-88%. What mismatched was almost only the
  texture (now and then the vertex type and colour): values a list sets that
  the caller of the recorded call had set already, so a record of the bytes
  that changed held nothing of them.
- **Records of what the commands write** (`build_command_bytes`,
  `g_command_bytes`, `ListFrame::seen` / `draw_seen`): each GE state command's
  bytes of the draw state, probed once from the state itself (on a fresh state
  and on one with texturing, lighting, fog, blending and the tests on, each
  command given sixteen values in turn); a draw's record is the values of every
  byte the list's commands up to it can write, the return's the same for all
  of them; a replay is the entry state with those bytes set. Lists with a
  command a replay cannot stand for (curved surfaces, the bounding box, jumps,
  calls, ends, signals, finishes, the origin, palette loads, texture flushes,
  transfers) are counted as not compilable. On a PC the table takes 3 ms to
  build.
- **The list census removed** (tests 122-125: `ListCensus`, its switch, its
  lines, the list reader's word, vertex and change counts): its questions are
  answered (tests 122-125 above). Its test is now tests/compiler_shadow_tests.cpp:
  a list called again (exact), after its caller's matrix changed (exact), the
  case tests 126-128 missed (now exact), and a list calling another (not
  compilable).
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the shadow test; the cost on a PC as in test 127 (0.23 ms a frame with
  the check against 0.20 off). Not built with VitaSDK, not run.

## Test 128 (renderer)

The shadow check's comparison corrected, and its mismatches named. Made on
test 127.

- **What test 126's check found** (it ran at 4 fps): 2,412-2,510 list calls a
  frame checked on the map, 519 in Replay17; 99-100% with a record of the
  same structure; of those 92.3-92.4% replayed exactly on the map and 91.3% in
  Replay17, about 7% of draws and returns mismatching. The CPU's speed at 444
  MHz by the timed loop: 54.95 turns a microsecond.
- **Left out of the comparison**: `environment_version` and `material_version`,
  counters that move whenever a register behind the lighting or the material
  is written; a replay sets them anew as decoding does, so a record's old
  values could never match (as with the state and program versions, already
  left out).
- **The mismatches by field** (`ShadowCensus::by_field`, `shadow_fields`): each
  mismatching draw or return counts each field of the draw state with a
  differing byte once, and the draw's own fields (primitive, count,
  addresses) apart; a second "compiler shadow" line names the six most.
- **Each line once**: after the census block a log of the last line wrote,
  with the census off, the line before it again (the shadow line twice in
  test 126's log).
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the census test (the known weakness counted as the texture's); the cost
  measured on a PC as in test 127 (0.22 ms a frame against 0.21 off). Not
  built with VitaSDK, not run.

## Test 127 (renderer)

The compiler shadow check made affordable. Made on test 126.

- **What test 126 did**: with its shadow check on, the map ran at 4 fps. It
  checked every called list (about 1,500 calls a frame), taking the 928-byte
  state at each call's entry, at each of its draws and at its return, each as
  a new allocation, then diffing and comparing them. Measured on a PC with
  1,500 calls of two draws a frame: decoding 0.20 ms a frame with the check
  off, 2.94 ms with it on every call, about 14 times.
- **One call in 251 checked** (`g_shadow_sample`, `g_shadow_turn`,
  `set_compiler_shadow_sample` for the tests): counted once over all calls,
  not per list (a table lookup on every call); 251 a prime, so no fixed
  pattern of calls keeps landing on the same lists. About six checks a frame;
  on the PC the same frame decodes in 0.24 ms against 0.22 with the check off.
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the census test (which checks every call); the cost measured on the PC
  (tests/ has the census test; the benchmark was a scratch program). Not built
  with VitaSDK, not run.

## Test 126 (renderer)

The display-list compiler's shadow run; the CPU's speed measured. Made on test
125.

- **What test 125 showed** (Replay17 at 333, 444 and 500 MHz; the map test at
  444 and 500): the game's code scales with the CPU clock almost entirely
  (52.4, 38.0, 35.8 ms a frame; a fit of a part with the clock and a part
  without gives 38.6 and 0.6 ms at 444), the list reader entirely, the drawing
  thread about 21 ms with it and 13 without (its waits on the GPU and memory).
  On the map, drawing costs the game thread 3.2 ms a frame at 444 MHz and 4.3
  at 500, all of it the renderer's CPU work (no different with the GPU's draws
  off); with drawing off the game's code scales with the clock exactly. The
  power service gave 444 MHz in every line, whatever PSVshellPlus had set.
- **The shadow run** (`set_compiler_shadow`, `ShadowRecord`, `ShadowPatch`,
  `GeState::shadow_state_bytes`; Engine settings, "Compiler shadow check
  (slows the list reader)", off at every start): at a called list's entry the
  state a draw would have (fill_draw_state, as bytes, the draw's own fields
  apart, as tests/ge_version_tests.cpp compares); at each of its draws and at
  its return the same; its structure is its words with bone data (0x2B)
  masked. A list's record holds, for each draw and the return, the bytes that
  differed from the entry state, and the draws' own fields. A later call of
  the same structure replays it (its entry state with those bytes written
  over) beside the decoding, and the two are compared; then the call is
  recorded again. Known weakness, which the check catches: a value a list sets
  that its first caller had set already is not in the record (a real compiler
  will need which fields each command writes).
- **The test** adds: a list called again (exact), after its caller's world
  matrix changed (exact: the list leaves it), and called first by a caller
  that set what the list sets, then by one that did not (caught).
- **The CPU's speed on the [perf] line** ("loop N/us"): eight dependent
  additions a turn, the best of three runs of 5,000 turns, once a second.
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the census test. Not built with VitaSDK, not run.

## Test 125 (renderer)

The list census behind a switch: a clean baseline. Made on test 124.

- **What test 124 showed**: what changes in a list between frames is its bone
  matrices' data: 96-100% of the differing words in every report, never a
  change of length, never the version of two frames before (the game writes
  fresh bones into the same lists), about one matrix (12 words) a changing
  list. So a compiled list's bone-data words can be its parameters, the other
  words its structure. The opaque check's memo: 3-69 full scans a frame
  against 100-2,350 reuses; where test 123 scanned over 40,000 vertices a
  frame, the drawing thread's "its programs" share 23.4% to 4.2%, the drawing
  thread 39.2 ms a frame to 26.4 (medians; not the same scenes). The list
  reader was slower (about 40 ms a frame in the heaviest scenes against 29-34),
  the census's own cost.
- **The census off unless switched on** (`set_list_census`, `list_census_on`,
  `GeState::census_now_`; Engine settings, "List census (slows the list
  reader)", not kept): off, the reader keeps only the calls' depth (a push and
  a pop a call, so turning it on mid-frame finds the depth right) and hashes,
  copies and counts nothing; the renderer logs no census lines.
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the census test (which turns the census on). Not built with VitaSDK, not
  run.

## Test 124 (renderer)

The opaque check remembers; what changes in lists between frames. Made on test
123.

- **What test 123 showed**: each list that draws does so in one run of one
  program and one state (the runs equal the calls with draws in every report),
  so merging makes one draw of each call: 2,000-5,000 list draws a frame to
  200-600; 64-83% of the words the reader reads are in called lists; the lists'
  vertices as the time before in every look (13,000-41,000 a report); but a
  list's first call in a frame is as the frame before only 63-91% of the time
  (test 122's 87-93% counted repeat calls in the same frame). And test 119's
  opaque check read 62,000-65,000 vertices a frame in the heaviest scenes, the
  drawing thread's "its programs" stage at 22-25% there (4% in test 111).
- **The opaque check remembers** (`AlphaMemo`, `g_alpha_memo`): its answer by
  vertex address, count, stride and colour format, used with a look at three
  vertices (an "all 255" answer: the first, middle and last; a "not": the one
  found below 255), each looked at whole again at least every 32 frames. An
  "opaque check:" line counts scans and reused answers a frame.
- **What changes between frames** (`ListFrame::capture` / `words`,
  `SeenList::previous` / `before_previous`, `change_kind`): a list's first call
  in a frame keeps its words; against the frame before's, a list that differs
  counts the words that differ (by the command each belongs to: bones, world,
  view, projection, texture matrix, material, lights, texture, palette, vertex
  and index addresses, BASE, draws, other), whether its length changed, and
  whether it is as two frames before. Two "lists changing" lines.
- **The test** adds: a list as the frame before (not counted), one bone word
  changed (one list, one word, bones, the same length), and two versions in
  turn (as two frames before).
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the census test. Not built with VitaSDK, not run.

## Test 123 (renderer)

The list census, second part: words, frames, vertices. Made on test 122.

- **What test 122 showed** (map, fights with assists, a high-poly battle with
  EX bursts and a summon): in battle frames 2,308 draws a frame inside called
  lists against 299 live (high poly: 5,014 against 317; map and menus: 734
  against 206); 92% of calls (91%, 82%) finding their list as the time before;
  their draws in 354 runs of one program a frame (262; 253), the runs of one
  whole state the same. The versions move when a command changes the state,
  matrices' data words included (ge_state.cpp), so that sameness is the lists':
  no transform changes between the draws inside a model list.
- **What this adds** (`ListCensus::live_words` / `list_words`, `first_calls` /
  `first_calls_unchanged`, `vertex_checked` / `vertex_unchanged`;
  `list_census_frame`, called at the list reader's flip): the words read
  inside and outside called lists; each list's first call in a frame against
  its first call in an earlier frame (test 122's "found as the time before"
  counted later calls in the same frame too); and, on one call in eight of
  each list, a hash of the vertices (and indices) its draws read, against the
  last one looked at. A second "lists:" line gives them.
- **Fixed**: the census's counts were added with a load and a store while the
  reporter took them on another thread, so a count taken between the two was
  written back and shown again ("found as the time before" read 188-259% in
  three of test 122's reports); now an atomic add. And the calls with at least
  one draw are counted (the runs of one program are counted within each call,
  a call's first draw starting one, so runs never span calls).
- **The test** (tests/list_census_tests.cpp) adds: a list called once a frame
  for 17 frames (16 first calls, all as before; its vertices looked at twice,
  as before both times; 85 words read in it, 51 outside), then its vertices
  changed and its words not (8 first calls as before; the one look at its
  vertices finds them changed).
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the census test. Not built with VitaSDK, not run.

## Test 122 (renderer)

The list census: where the draws come from. Made on test 121.

- **Why**: the renderer reads every GE command of every frame (the list reader,
  about 21 ms a battle frame) and hands on about 3,500 draws of about 10
  vertices (the drawing thread, about 33 ms). The port's binary survey found
  that the game's model renderer CALLs command lists stored with its models
  (port-src/docs/port/binary-survey.md 4.1). If most draws come from such
  lists and the lists do not change, they can be decoded once and kept, and
  their many small draws merged: a display-list compiler. This counts whether
  that is so before anything is built.
- **The census** (`GeState::list_enter` / `list_leave`, `ListFrame`,
  `list_census_take`; a "lists:" line in the renderer's report): each list
  entered by CALL (or the signal form of call) keeps a hash of its words and
  counts its draws and the runs of draws of one program and of one state they
  make; at its RET the hash is weighed against the one that address had the
  time before. Draws outside any called list count as live.
- **A test** (tests/list_census_tests.cpp, in CMake): a frame list calling a
  stored list of three draws (a program change before the third), run twice,
  then with the stored list changed: live 2, in lists 6, calls 2, one found as
  before, one list, four runs of one program; the changed list not counted as
  before.
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  and the new one. Not built with VitaSDK, not run.

## Test 121 (renderer)

Cleaned up: the camera as before, opaque drawing always on, clocks logged.
Made on test 120.

- **What test 120 showed** (one session, 444 MHz, Replay17 three times): opaque
  drawing off, 22.04 fps, 3 seconds under 17, the game's code 42.0 ms a frame,
  waiting on the renderer 4.03; on as in test 116, 21.87, 7, 42.0, 4.49 (22
  draws a frame opaque); on with test 119's part, 22.79, 3, 40.6, 3.29 (117
  draws a frame opaque). Test 116's part alone does nothing, and test 116's
  "37.1 ms" run (log1) was an unusually good one, not its doing; test 119's part
  gives a little, about 3%.
- **The world map's upward tilt back to 50 degrees** (port-src/port/host/
  d012_camera.cpp as in test 113 and before): the sky's edge is at a different
  height depending on where the player stands, so no limit hides it. The
  choices of tests 117-120 are gone.
- **Opaque drawing always on**, with test 119's part; "Draw opaque things
  opaque" and "Also by vertex colour" off the Settings page.
- **The clocks on the [perf] line** (perf/frame_stats.cpp: " | cpu N gpu N
  MHz", each second, on the Vita): a tool can change them while the game runs,
  and the start's line alone did not show it.
- Checked: the Vita files compile against stand-in SDK headers (frame_stats.cpp
  for the desktop too); the host tests. Not built with VitaSDK, not run.

## Test 120 (renderer)

The world map's upward limit in half degrees. Made on test 119.

- **What test 119 showed**, Replay17 at 444 MHz: 127 draws a frame drawn
  opaque (23 in test 116), the vertex-alpha check passing 210 a frame (12,300
  vertices), 155 a frame then held back by their texture; 22.08 fps, 9
  seconds under 17, the game's code 42.1 ms a frame, the game waiting on the
  renderer 4.0 ms (5.9-7.1 in tests 116-118). The game's code took 42.0 ms
  with opaque off at 444 MHz and 37.3 at 555; test 116's "opaque on, 444 MHz"
  run took 37.1, the 555 MHz figure, and opaque drawing changes the GPU's work,
  not the game's code; the CPU was not at 555 in that run (the player's word),
  so either test 116's opaque drawing took 5 ms off the game's code (less
  contention for memory) and test 119's part undid it (it reads every vertex of
  those draws again, rechecks repeats, and keeps no memo of their state), or
  that run was unusually good. Opaque drawing's own effect on the renderer:
  the game waiting on it 4.0 ms a frame against 5.9-7.1.
- **Test 119's part on a switch of its own** (`g_opaque_vertices_wanted`;
  Engine settings, "Also by vertex colour (test 119)", under "Draw opaque
  things opaque"): off, opaque drawing is test 116's (no vertices looked at,
  the memo kept); three Replay17 runs in one session weigh the two.
- **The upward limit** (port-src/port/host/d012_camera.cpp: `g_tilt_up` in
  tenths of a degree): 12.5, 13, 13.5, 14 or 14.5 degrees, 13.5 until picked
  (test 119: 12 was close).
- Checked: d012_camera.cpp compiles for the Vita (stand-in SDK headers) and the
  desktop. Not built with VitaSDK, not run.

## Test 119 (renderer)

More draws opaque: by their vertices' own alpha. Made on test 118.

- **What test 118 showed**: in battle frames, 234 draws a frame (about 12,000
  vertices) held back from opaque only by their vertex colour's own alpha, 227
  of them with every vertex at 255; 23 drawn opaque. Replay17 at 555 MHz with
  opaque on: 22.94 fps, 5 seconds under 17, the game's code 37.4 ms a frame
  (444 MHz, test 116: 23.32, 0, 37.1): the faster CPU adds nothing on top of
  opaque drawing; the game waits on the renderer 7.1 ms a frame. Over the
  replay the drawing thread went from 30.2 to 36.5 ms a frame for the same
  ~3,550 draws, fps from 24.3 to 22.6, as effects build up. Replay18 (high
  poly): 22.26 fps, the drawing thread 42.8 ms a frame for 5,900 draws.
- **Opaque by vertex alpha** (`vertex_alpha_255`, `g_repeat_opaque_by_vertices`):
  a GPU-vertex draw whose alpha comes from its vertex colour (8888, 4444,
  5551) has its vertices looked at; every one 255, it goes on to its texture's
  check and is drawn opaque when that is opaque too. Such a state leaves no
  memo (the next draw of it is looked at the full way), and a draw repeating
  it has its own vertices looked at, going the full way if one is below 255.
  The "opaque:" line now gives the draws whose vertex alpha was all 255, then
  those held back, by why.
- **The world map's upward limit**: 5, 7, 10, 12, 15 or 17 degrees, 12 until
  picked (test 118: 20 still showed the sky's edge).
- Checked: the Vita files and d012_camera.cpp compile against stand-in SDK
  headers; the host tests. Not built with VitaSDK, not run.

## Test 118 (renderer)

Why draws are not drawn opaque, counted. Made on test 117.

- **The counts** (`OpaqueWhy`, `g_opaque_why`; an "opaque:" line in the log):
  each draw that is blended or alpha-tested and not drawn opaque says why,
  with its vertices: its vertex colour's own alpha (8888, 4444, 5551 colours,
  which test 116 does not look into), its texture (a texel below 255), its
  material or light (an alpha below 255), its blend (not by its alpha onto one
  less it, or double alpha), its alpha test (one 1.0 fails), or another buffer
  as its texture. Those held back only by their vertex colour have their
  vertices' alpha looked at as they are drawn: the ones whose every vertex is
  255 are counted apart, the draws a later build could draw opaque. Counted
  only: drawing as in test 117.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 117 (renderer)

The world map's upward limit chosen on the Settings page. Made on test 116.

- **What test 116 showed, on Replay17**: with opaque things drawn opaque (the
  default, on at every start), 23.32 fps and no second under 17 fps, the
  game's code 37.1 ms a frame; turned off, 21.90 fps and 7 seconds under 17,
  the game's code 42.0 ms; off at 555 MHz, 23.04 fps and 5 seconds under 17,
  the game's code 37.3 ms. About 21 draws a frame are drawn opaque (the stage
  and the characters' large parts); the GPU's lighter work leaves the game's
  code more of the memory bus, as the CPU at 555 MHz would.
- **The upward limit on the Settings page** (port-src/port/host/d012_camera.cpp:
  `g_tilt_up`, `kTiltUpChoices`): under "Overworld vertical camera", "Looks up
  at most N degrees" for N of 20, 24, 27, 30, 35, 40, 45; picking one unpicks
  the others, and the choice is kept in the settings file. 27 until picked
  (the constant of test 115).
- Checked: d012_camera.cpp compiles for the Vita (stand-in SDK headers) and
  the desktop. Not built with VitaSDK, not run.

## Test 116 (renderer)

Opaque things drawn opaque. Made on test 115.

- **Why**: in battle the GPU is the wall (test 114: Replay17 with the CPU at
  555 MHz, the GPU at 222, the game's code 11% faster, the frame 5%, the game
  waiting on the renderer 7.3 ms a frame against 4.6), and the stage and
  characters' scene is its largest part (16-22 ms, about 3.2 million pixels
  over a 0.5 million pixel screen, nearly all blended and alpha-tested, as the
  GPU profiles of tests 98-103 showed). A blended or discarding draw is never
  hidden by the GPU's hidden-surface removal: every pixel of it is shaded.
- **The change** (`submit_draw`, `Texture::opaque`, `all_opaque`,
  `decode_paletted`'s opaque_out; Engine settings, "Draw opaque things
  opaque"): a draw blended by its alpha onto one less it (or not blended),
  without double alpha, whose alpha test (if any) passes 1.0, and whose alpha
  is 1.0 at every pixel, is drawn with blending and the alpha test off: the
  same colours, and opaque to the GPU. Its alpha is 1.0 when its vertices' is
  (a CPU-vertex draw: every vertex colour's alpha 255; a GPU-vertex one: the
  material's alpha, or a 5-6-5 vertex colour's, and for a lit one the ambient
  light's alpha too) and its texture's is (every texel 255, found as it is
  decoded; a paletted one, every colour its indices can pick; not needed for
  decal or a colour-only texture). Its texture is looked up before its
  programs for that. The "effects" line counts the draws a frame drawn opaque.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 115 (renderer)

The world map's upward tilt to 27 degrees. Made on test 114.

- **What test 114's log showed**: Replay17 at 444 MHz 21.92 fps (8 s under
  17), the game's code 41.7 ms a frame, waiting on the renderer 4.64; at 555
  MHz (set outside the port) 23.07 fps (5 s under 17), the game's code 36.9
  ms, waiting on the renderer 7.29, the drawing thread 33.6 against 32.9: the
  CPU 25% faster, the game's code 11% faster and the frame 5%, the GPU (222 MHz
  in both) the wall in battle. Replay18 (the high-poly model) 22.07 fps.
- **`kTiltLowest` -27 degrees** (port-src/port/host/d012_camera.cpp; -45 in test
  114, -50 before): looking further up still showed the sky's edge.

## Test 114 (renderer)

Settled switches off the Settings page; 4x in battles out. Made on test 113.

- **What test 113 showed**: with 4x in split frames, Replay17 ran 21.44 fps on
  average but 48 of 176 seconds under 17 fps (6 in tests 110 and 112), the game
  waiting on the renderer 11.2 ms a frame (4.9 before); turned off, as before.
  The 32 MiB parameter buffer was taken ("parameter buffer 32 MiB"); no change
  can be seen from it. Replay18 (the high-poly model) 20.84 fps, the drawing
  thread 43.0 ms a frame.
- **Off the Settings page, always on**: "Pipe indices kept by each side" and
  "Repeated draws grouped in the pipe" (test 96), "Half-precision shading" and
  "Leave out alpha tests that change nothing" (test 100), "Off-screen buffers
  at the size they use" (tests 102, 112), "Read buffers without copying" (test
  105), "Batch strips as strips" (test 112), "Cut effects to what they draw"
  (tests 107-111), "Small paletted textures as colour" (test 107). **Off**: the
  batch census (it settled the matrix palette, test 113's notes).
- **4x in split frames out** (test 113): 4x again only in frames drawn in one
  scene.
- **The world map's upward tilt to 45 degrees** (`kTiltLowest` in
  port-src/port/host/d012_camera.cpp; 50 before): looking up further showed the
  sky's edge, black, at the top of the picture.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 113 (renderer)

4x in battles; a larger parameter buffer; off-screen surfaces never shrink.
Made on test 112.

- **What test 112 showed, on Replay17 (the same 179 s as tests 110 and
  111)**: 21.83 fps (21.74 and 21.90), the drawing thread 33.4 ms a frame
  (30.9 and 33.2): with holding out the drawing thread kept test 111's time,
  so that was not holding's. The effect buffer's surface still went between
  1024 and 512 square. The batch census, over a heavy stretch: 142-444
  batches a frame; a draw did not join the one before for programs (54-177 a
  frame), its texture (37-85), bones (22-64), strip or list (18-50), its
  transform alone 0-3: a matrix palette for transforms would take 218 batches
  to 210 and is not worth making.
- **4x in split frames** (Engine settings, "4x anti-aliasing in split scenes
  too", on): 4x was turned off in frames drawn in several scenes, for its
  cost (each break stores and loads a 4x depth buffer, 8 MiB each way, and
  resolves the picture); now it stays on there too unless turned off.
- **Parameter buffer 32 MiB** (twice SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
  the default if refused, said in the log): every scene in flight shares it,
  and when it fills the GPU draws a scene in parts.
- **Off-screen surfaces only grow** (`size_offscreen`): a draw with a shorter
  row no longer shrinks the surface, which ended its scene; how much of it a
  scene draws is its target's (test 112).
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 112 (renderer)

Holding out; off-screen targets sized to their reach; strips batched as
strips; bigger follower groups; the batch census on a switch. Made on test
111.

- **What test 111 showed, on Replay17 against test 110 (the same replay, the
  same 179 s)**: 21.85 fps against 21.77, the drawing thread 33.2 ms a frame
  against 30.9, the game waiting on the renderer 4.95 ms against 4.27. Holding
  caught 46 off-screen draws a frame but they were drawn 3 times a frame (the
  game reads the buffer three times a frame, each read needing what was drawn
  before it), so the screen stayed in 4-5 scenes; copying their vertices cost
  the drawing thread. Effect quads: 46 a frame cut, 84,000 pixels a frame left
  out (182 a frame whose texture fills them).
- **Holding out** (`State::held`, `flush_held`, its setting, the log's "not
  held" counts).
- **Off-screen targets sized to their reach** (`Offscreen::reach_x` /
  `reach_y`, `offscreen_fit`; Engine settings, "Off-screen buffers at the size
  they use"): each buffer keeps how far its draws reach (twice their scissor),
  and each scene's target is the smallest that covers it: 128 or 256 square
  (new), 512 square, the 1024 one's top half (test 102), or the surface. A draw
  that reaches further ends the scene; the next is large enough. A surface given
  to another buffer starts over. The GPU profile says a scene's target where
  smaller than its surface.
- **Strips batched as strips** (`Batch::strip`; Engine settings, "Batch strips
  as strips"): a GPU-vertex strip without indices joins a strip batch: the
  batch's last index and the strip's first (again where the count is odd, so
  its first triangle faces as its own did), then its vertices in order;
  triangles of no area join them. A 10-vertex strip: 12-13 indices against 24
  as a list. Strips and lists are batched apart (the census's "strip or
  list"). Checked on its own: 2,000 random runs of strips, every triangle kept
  with its winding and none added.
- **Up to 32 repeated draws a pipe item** (16 before; 384 KiB more of the
  pipe).
- **The batch census on a switch** (Engine settings, "Count why batches
  break"; the D012_BATCH_CENSUS variable before).
- Not done: a separate fast path for followers (the per-draw work it would skip
  is a few atomic stores; test 107 showed skipping a stage's work need not
  shorten it); a matrix palette, until the census shows transforms break most
  batches.
- Checked: the Vita files compile against stand-in SDK headers; the strip
  joining on its own; the host tests. Not built with VitaSDK, not run.

## Test 111 (renderer)

From test 110's log: menus, effects, off-screen draws. Made on test 110.

- **What test 110's log showed**: 2D quads left whole, a frame: 135 depth
  written, 33 with no rectangles (a texture over 128 texels), 2 not 4 corners;
  0.06 cut. Off-screen draws not held, a frame: 100 GPU-vertex, 1 reading
  another buffer. The replay menu's stutters were the game's own loading (its
  code 34-512 ms a frame), as in test 106's log, but for one: the game waited
  100 ms on the renderer while the menu's textures came (52 to 188 in
  seconds). The summons: the game's code 48-59 ms a frame, and the GPU
  behind (the drawing thread waiting to queue frames up to 38% of its time),
  the screen in five scenes a frame.
- **Rectangles found as textures are decoded** (`contributing_boxes` on the
  texels in ordinary memory: the paletted ones decoded there first, then
  copied to video memory; the 32-bit ones read from the game's memory; the
  others from the decode buffer): test 107 read each new texture back from
  video memory, which the CPU reads slowly. Textures up to 256 x 256 (128
  before); paletted ones kept paletted (over 128) have none.
- **Depth-writing quads cut where their alpha test drops alpha 0**
  (`trim_quad`): a pixel whose texel has alpha 0 has alpha 0 (modulate, blend,
  replace: not decal); where the alpha test drops it (above any reference, at
  least one above 0, equal to one above 0, not 0), it writes neither colour nor
  depth whatever the blend, so the alpha rectangle holds all the draw does.
  Otherwise as before, with the lit rectangle only for a modulated draw with
  no fog or specular. Checked on its own.
- **GPU-vertex off-screen draws held back** (`State::held_bytes`): their
  vertices (up to 256 KiB) copied when held, drawn from the copy. After the
  held draws are drawn the repeat path's state is dropped, so the draws after
  go the full way with their own state.
- Checked: the Vita files compile against stand-in SDK headers; `trim_quad` on
  its own; the host tests. Not built with VitaSDK, not run.

## Test 110

- **Test 109 measured**: the battle overlay's first install on the way into
  story mode 37.96 ms (its registrations prepared at boot in 504.9 ms; test
  107: 486 ms at that moment); the pauses left there (about 2.3 s) are the
  game's own loading code and its waits for data (one slow read: the 1.5 MiB
  overlay file, 159 ms). On the overworld, every function whole in locals was
  no faster again: drawing off 40.42 ms a frame on the game thread (test 106:
  40.04), drawing on 48.10-48.12 (46.86-47.26). Battles: 19.3 fps median
  (game code 41.2 + render 10.4 ms) and 22.3 (40.5 + 3.0).
- **The function list back to test 95's** (`vita/perf/gen_env.sh`).
- **Guest floats through the host pointer** (`lower_host_addressing`:
  `std::bit_cast<float>(aot_at_load32(host, off))` -> `aot_at_loadf(host,
  off)`, `aot_at_store32(host, off, bit_cast(fr))` -> `aot_at_storef(host, off,
  fr)`; 17,083 loads and 13,759 stores). Test 106's code: `std::bit_cast` 7.7%
  of the executed ARM instructions (an integer load and a move to the float
  register, or the reverse); now vldr/vstr with the offset in them. (Test 106
  took the float accessors out: without host addressing they were add + vldr
  for ldr + vmov, the same count, and the fuzz test found an lv.q difference;
  lv.q/sv.q stay as they are.) Checked: all 113 units compile; against test
  106's code unit 0107 differs in its 86 float accesses only; the difftest of
  0107, 0103, 0038, 0099 and 0024 in both modes (0024's chain mode: test 106's
  window-edge case at 0x08865488, the same values); the interpreter tests
  (block, vita-inline, vita-host, vita-host+hooks); the VFPU fuzz test as before.
- The renderer's test 110 merged (made on test 109: gxm_renderer.cpp and .hpp
  and vita_platform.cpp its own, unchanged; its build.sh lacked test 109's
  removal of the plugin's leftovers, which stays).

## Test 110 (renderer)

Test 107's effect changes made to apply, with their reasons logged. Made on
test 109.

- **What test 109's log showed**: no effect quad cut, in any battle ("0.0
  quads a frame cut"); 6 off-screen draws a frame held back and drawn 3 times
  a frame, so the screen still in 4-5 scenes a frame; 1,000-3,000 repeated
  draws a frame keeping their uniforms, with the drawing thread's time a draw
  unchanged (10.68 against 10.62 us in frames of 2,500-4,500 draws, 7.34
  against 7.36 in the high-poly mod's).
- **Effect quads**: `trim_quad` no longer asks for every colour channel
  written (a pixel that adds nothing changes no channel, whichever are
  written) nor for a clamped texture (with a repeating one, the filter takes
  the far edge's texels at each edge, so where the texture's rectangle reaches
  one edge nothing is cut at the other). Checked on its own: the cases of test
  107 again, alpha not written, a repeating texture lit to its right edge
  (left whole in u), and one lit in the middle (cut as a clamped one).
- **Why, in the log**: `trim_quad` answers why it left a 2D textured quad whole
  (`TrimWhy`: no rectangles (texture over 128 texels), not modulated, no
  texture alpha, fog, not blended by its alpha, another destination factor,
  depth written, not 4 corners, coordinates past 0-1, not a rectangle, all of
  it adds), and the off-screen draws not held are counted by why (`HoldWhy`:
  GPU vertices, bones, a texture in the game's memory, another buffer); two
  "effects" lines every report, a frame each.
- **Out**: test 107's repeated draws keeping their uniforms, and its setting.
- Checked: the Vita files compile against stand-in SDK headers; `trim_quad` on
  its own; the host tests. Not built with VitaSDK, not run.

## Test 109

- `build.sh` removes what the d012_pmu plugin left in build/ (its directory,
  d012_pmu.skprx, its log): the .bat keeps build/ when it mirrors the source,
  so a plugin built by tests 100-106 stayed there.
- **Every function of the main executable whole in locals, on top of host
  addressing** (`vita/perf/gen_env.sh`: `PSPRECOMP_FUNCTION_LOCALS=@all`; the
  overlays keep their own setting in regenerate.sh). Test 106's code (its line
  tables, the 13 hottest units, the map's block counts): 9.3 ARM instructions
  a guest instruction, 18.8% of them at block labels, reloading registers
  (93,289 labels did); test 98 tried @all before host addressing and was no
  faster. Checked: all 113 units compile; the difftest of the 13 hottest units
  in both modes identical to test 108's code (0107, 0103, 0099, 0037, 0038,
  0012, 0002, 0051, 0036, 0102), and in the exact-address check build for the
  four with window-edge cases (0053, 0046, 0024, 0091: 0 differ); the
  interpreter tests (vita-function, vita-inline, vita-host, vita-host+hooks).
- **Overlay registrations prepared before their first install**
  (`Runtime::capture_registrations`, `Runtime::adopt_parked`;
  `host/overlays.cpp`: `prepare_window`, `<prefix>_NO_OVERLAY_PREPARE`). Test
  107's log, from the main menu into story mode: the battle overlay's first
  install 486 ms with no frame (its 89,280 registrations made one by one into
  the function map and the direct tables), a restore of its parked
  registrations 34 ms. At the first install in a window, the window's other
  overlays are installed once into a recording (capture mode, per thread,
  changes nothing live) and kept as parked registrations: exactly what
  installing then parking leaves (the direct tables; the function map's
  entries are dropped by the next install either way, as after every park,
  and the decompiled overrides are registered again after each switch).
  Checked by `PortableKit/tests/overlay_prepare_tests.cpp`: an install against
  a prepared restore over the same window, 60,000 registrations with repeats,
  unaligned and out-of-window addresses, names not chainable: every slot's
  function and chain entry the same (54,873 filled), the main executable's
  untouched, the capture leaving the live tables alone.

## Test 108

- The game code's test 107 merged with the renderer's test 107 (both made on
  test 106: the renderer's gxm_renderer.cpp and .hpp and vita_platform.cpp its
  own, unchanged; its copies of pmu.hpp, the d012_pmu plugin and the build
  files are test 106's, which the game code's test 107 took out or changed).
- **-fsched-pressure off again** (`build.sh`: `GENERATED_SCHED` empty by
  default; the option stays): test 107 measured no gain, the game thread 40.41
  ms a frame on the map with drawing off (40.46 with the cpu_tweaks plugin)
  against test 106's 40.04. The compile options are test 106's again.
- **The cpu_tweaks prefetch plugin** (devnoname120/vita_cpu_tweaks, the
  Cortex-A9's L2 prefetch hint and the PL310's data prefetch on), measured on
  test 107: drawing off 41.10 ms a frame with it, 41.08 without; drawing on
  47.09-47.43 and 47.31-47.36: no gain. The game and the renderer are not held
  back by streaming memory reads.
- Checked: the timed, geometry and GE version tests pass; no new compiler
  message in the changed host files against the renderer's tree.

## Test 107 (renderer)

Battles: effects drawn only where they add something, small paletted
textures as colour, repeated draws keeping their uniforms. Made on test 106.

- **Why** (test 106's log, three battles): the effect drops are the GPU's (the
  drawing thread waited 19-36% of its time to queue frames, the GPU finished
  them 57-110 ms after the flip; the game itself 37 ms); the high-poly mod's
  battle is the drawing thread's (5,500 draws a frame, busy 88% of its time,
  the list reader waiting for room; its uniforms 11-13% of its time, copying
  vertices 12-14%, listing triangles 9-10%, comparing with the batch 8-10%).
  The renderer's long per-frame line was cut at about 400 characters (the
  log's limit), so the draws held back and the screen scenes a frame (test
  105) never showed.
- **Effect quads cut to what their texture adds** (`trim_quad`,
  `Texture::alpha_box` / `lit_box`, `contributing_boxes`; Engine settings,
  "Cut effects to what they draw"): for each texture of 128 x 128 texels or
  fewer, when it is uploaded, the rectangle of texels with alpha and the one
  with alpha and colour. A 2D quad modulated by such a texture (its alpha
  used, clamped, no fog or specular), blended by the source's alpha onto the
  destination (plus it, or by one less the alpha), with no depth written and
  every channel written, adds nothing outside that rectangle: it is cut to the
  rectangle and a texel more on each side (the filter), its texture
  coordinates with it; one whose texture has nothing in it is not drawn. The
  quad must be a rectangle on the screen whose coordinates follow it within 0
  to 1. Checked on its own: a full-screen quad of a 128 x 64 texture lit in
  texels 32-95 by 16-47 keeps exactly u 31-97 and v 15-49 (in 128ths and
  64ths), 73% of its pixels left out; the cases that must be left alone are.
- **Small paletted textures as colour** (Engine settings, "Small paletted
  textures as colour"): CLUT4 and CLUT8 textures of 128 x 128 or fewer are
  decoded to 32-bit colour, like the other formats, instead of kept as a
  palette and a byte a texel: the GPU samples them without a palette lookup;
  the same colours.
- **Repeated draws keep their uniforms** (`g_uniforms_epoch`; Engine settings,
  "Repeated draws keep their uniforms"): a repeated draw without bones, of the
  very state the uniforms were last worked out for (its repeat epoch), reuses
  them; they are the same (the state is, and there are no bones).
- **The per-frame line in two** (at "render to texture:"), and a third,
  "effects: ...": quads cut, pixels left out, quads not drawn, repeated draws
  that kept their uniforms, a frame.
- Checked: the Vita files compile against stand-in SDK headers; `trim_quad` on
  its own; the host tests. Not built with VitaSDK, not run.

## Test 107 (game code)

- **The game code compiled with -fsched-pressure** (`build.sh`:
  `PSPRECOMP_GENERATED_SCHED` from `GENERATED_SCHED`, default
  -fsched-pressure; a second single-option slot beside
  `PSPRECOMP_GENERATED_TUNE` in the five places that compile generated
  code). Why: test 106's line tables (hand-decoded Thumb-2) show register
  moves and stack spills around nearly every line, e.g. `g29 += 32` as one
  ADD.W among four MOVs and a spill: GCC's first scheduling pass reorders
  before register allocation without regard to pressure, on a core with 13
  usable registers and code with dozens of guest values live. Only order and
  register choice change.
- **The performance counters taken out entirely**: the d012_pmu kernel plugin
  (port-src/port/vita/pmu_plugin) and its build step in build.sh,
  host/bench/pmu.hpp, the per-frame read in present_frame, the [pmu] lines of
  the map test, the README section, the .bat files' copy of the plugin. Neither
  route worked (the kernel keeps PMUSERENR.EN off on the game's core; the
  kernel's own monitor, ScePamgr, is not resolved for a game on retail).
- **Test 106 measured** (map, drawing off): the game thread 40.04 ms a frame
  (frames 40.72), against test 103's 41.58 (42.18) at a comparable spot:
  host addressing about 1.5 ms a frame (about 4%). Drawing on 46.86-47.26
  (test 103: 48.13-48.34). Its line tables (unit 0107): a guest load about
  2.3 ARM instructions, against 6.2 in test 105's code.

## Test 106


Merged with the renderer's second test 105 (made on test 104, like its first:
gxm_renderer.cpp and .hpp and vita_platform.cpp its own, unchanged; the copy
engine out, off-screen buffers read without a copy, off-screen draws held back
for fewer screen scenes; its entry below).

- **Host addressing: every guest memory access through a base register and an
  offset generated as the register's host pointer plus the offset**
  (`tools/codegen_main.cpp`, `lower_host_addressing`; on by default with the
  masked view, `PSPRECOMP_AOT_HOST_ADDRESSING=0` turns it off;
  `corpus_abi.hpp`: `aot_host`, `aot_at_load8/16/32`, `aot_at_store8/16/32`;
  each entry function keeps main RAM's pointer in a local, `aot_ram`).
  Why: test 105's line tables (unit 0107, today's code) put a guest load at
  about 6.3 ARM instructions (about 4 of them address arithmetic and spills)
  and a store at about 3.5: every access computed (register + offset) & mask
  anew. Now the masked register is the same expression for every access
  through it until it changes, so the compiler computes it once, and each
  access can be one ldr/str with the offset in it. 193,422 accesses change
  (34,000 with computed addresses, the VFPU's quad lanes and lwl/lwr, do not).
  On a PC (x86 folds base + index + offset into one access already): unit
  0107 56,788 -> 56,282 instructions; the Vita's figure is the build's.
- The overlays keep the old addressing (`regenerate.sh`:
  `D012_OVERLAY_HOST_ADDRESSING`, default 0): the checks above were on the
  main executable.
- **Guard zones**: GuestMemory's RAM and video memory (`GuardedBytes`, a
  vector with 64 KiB reserved and zeroed on both sides) and the difftest's RAM
  (`kRamGuard`). host + offset differs from masking base + offset only where it
  crosses the masked window's edge (within 32 KiB of it: kernel space on the
  PSP, never a game's); the old code wrapped around to the other end, the new
  reaches the reserved bytes.
- Checked: all 113 units compile; the difftest (the test-82 harness, now in
  the tree with `--ignore-call` and the guard zones) on the 13 hottest units
  in both modes: identical, except cases at the window's edge, each shown to
  be that by a check build that computes the exact old address from the host
  pointer (units 0053, 0046, 0024, one case of 0091: 0 differ with it); unit
  0091's other three (VFPU register 50 at calls to 0x089A2568) appear only in
  a whole-unit run after time-outs and go away with a longer limit (the
  harness's carry-over); the interpreter tests pass, with two new
  configurations on the masked view (`vita-host`, `vita-host+hooks`: 1,800
  cases each); the VFPU fuzz test as before (its new masked configuration
  `vita+host`: the same three differences with and without host addressing).
- Tried and taken out again: guest floats (lwc1/swc1, lv.q/sv.q) moved
  straight between memory and a float register (`aot_loadf`/`aot_storef`,
  still in corpus_abi.hpp, unused). On the Vita it would have been add + vldr
  for ldr + vmov (the same count), and the fuzz test found a new difference
  with it (an lv.q in f015 of seed 1).

## Test 105

The game code's test 105 (below: the kernel's performance monitor taken out,
it crashed test 104 at boot) merged with the renderer's test 105 (below), both
made on test 104. The renderer's six changed files (timed_tests.cpp and .hpp,
timed_tests_tests.cpp, gxm_renderer.cpp and .hpp, hle_media.cpp) are its own,
unchanged; the game code's (pmu.hpp, build.sh, port-src/port/CMakeLists.txt)
its own. Checked: the timed, geometry and GE version tests pass; no new
compiler message in the changed host files against the renderer's tree.

## Test 105 (renderer)

The contention test played; the copy engine out; off-screen buffers read
without a copy; off-screen draws held back so the screen is drawn in fewer
scenes. Made on test 104.

- **What test 104's contention test measured** (15 s phases, running through
  the leaves on the map): the game thread's own time 44.76 ms a frame with the
  renderer whole; on every other frame without the GPU's draws +0.07 (so about
  0 on every frame), without the drawing thread's work -0.94 (about -1.9),
  without everything from handing draws over on -1.08 (about -2.2), the
  margins about as wide (+/- 1.3-1.6 ms a frame in frame time). The renderer
  costs the game's code about 2 ms a frame there, nearly all of it the drawing
  thread's work. The GPU profile's times were right (no frame over 54 ms on
  the GPU in its recordings). The copy engine copied the off-screen buffer
  without a fault and was no faster than the shader copy: -0.2, -1.0 and +3.0
  ms a frame in three recordings.
- **The contention test is played, not driven**: each phase leaves its part of
  the renderer's work out on every other frame only, so the picture moves at
  half the rate and the player plays on: B no draws reaching the GPU on the
  drawing thread's odd frames, C the drawing thread dropping every draw of its
  odd frames (`gxm::odd_frame`), D the list reader dropping every draw of its
  own odd frames (`g_reader_frames`). Each thread drops whole frames of its
  own, so the frames drawn are drawn right. Each comparison is against A and
  gives the game thread's own time and twice it. 15 s a phase (2 minutes).
- **The copy engine out** (`transfer_copy`, the off-screen scenes' sync object,
  its setting, the GPU recordings' switching it every 5 s and their closing
  comparison): no faster, as above.
- **Off-screen buffers read without a copy** (`State::Area`, `scene_written`,
  `scene_read`; Engine settings, "Read buffers without copying"): a draw that
  reads the off-screen buffer it draws into got a copy of it every time (a
  scene of its own and 1.6-4.3 ms of GPU a frame in tests 98-104). A scene is
  drawn tile by tile, each tile written out as it is done, so a draw may read
  its own buffer only where nothing in its scene writes, before or after it.
  Now a 2D draw (its vertices in the buffer's pixels, its texture coordinates
  in its texels) whose area read (two texels wider, for the filter) is apart
  from what it writes and from all its scene wrote before it reads the buffer
  itself; a later draw that would write where the scene read ends the scene
  first; a repeated draw into such a scene goes the full way; anything else
  still reads a copy. The renderer's line counts both ("draws reading it
  without one").
- **Off-screen draws held back** (`State::held`, `flush_held`; Engine
  settings, "Hold off-screen draws back"): the game interleaves the screen's
  draws with off-screen ones, and every change of buffer ends a scene, the
  screen's colour and depth stored and loaded again (about 2.5 ms of GPU each;
  five screen scenes a battle frame in tests 98-104, where the GPU is busy
  37-45 ms a frame). An off-screen draw is now held, and the screen's scene runs
  on, when drawing it later gives what drawing it now would: its vertices
  worked out on the CPU (copied with it), no bones, no texture or its own
  buffer. The held draws (one buffer's at a time) are drawn in order, in one
  scene of their buffer, before a draw that reads anywhere in that buffer or
  draws into it without being held, before a held draw for another buffer, a
  block transfer, and the flip; repeated draws go the full way while any are
  held. In the battle frames of tests 98-104 (screen, buffer, screen, buffer
  reading itself, screen reading the buffer, buffer, screen, another buffer,
  screen) that leaves three screen scenes of five. The renderer's line counts
  the draws held a frame and how often they were drawn; its "scenes a frame"
  shows the screen's.
- Checked: the Vita files compile against stand-in SDK headers; the host tests
  (the simulated test with the new comparisons and phases). Not built with
  VitaSDK, not run.

## Test 105 (game code)

- **The kernel's performance monitor taken out: it crashed test 104 at
  boot.** The core dump (psp2core, the main thread DISS00012): stop reason
  0x30003 (prefetch abort), pc 0x00000000, r0 0x40010003 (the thread's own
  id, the argument of sceKernelPerfArmPmonOpen), lr in the game's code. With
  the four functions asked for by name, ScePamgr's stubs were linked, but on a
  retail Vita the loader does not resolve that library for a game: the stub
  jumped to address 0 (a null check could not see it: the stub exists, its
  target does not). The calls, their link and build.sh's search for them are
  gone; the d012_pmu path and the [pmu] lines stay as in test 102.

## Test 104

The game code's test 104 (below) merged with the renderer's test 104 (below;
made on the renderer's test 103, so its copies of the game code's files were
test 101's and are not taken). Its seven changed files: timed_tests.hpp,
timed_tests_tests.cpp, gxm_renderer.cpp and .hpp, hle_media.cpp and
vita_platform.cpp its own, unchanged; timed_tests.cpp takes both (its 40 added
lines, the game code's per-phase [pmu] lines). Checked: the timed (with its
contention test), geometry and GE version tests pass; no new compiler message
in the changed host files against the renderer's tree.

## Test 104 (renderer)

The renderer's contention with the game measured; two fixes. Made on test 103.

- **The contention test** ("Test renderer changes": `RenderMemory::cpu_work`,
  `gxm::cpu_work`): A the renderer whole, B no draws reaching the GPU, C the
  drawing thread dropping every draw it is handed, D the list reader dropping
  every draw (lists still read; flips, signals and the ends of lists still
  handed over); A B C D D C B A, 30 s each. The picture stands still in B, C
  and D, so the test runs the character itself: it holds the analog stick,
  turning it once round every 6 s at full tilt (`bench::steering`, read where
  the game's pad is sampled), and the character runs in circles where the
  test began (the leaves, which only show moving). The comparisons now give the game
  thread's own run time too (B against A the GPU's draws, C against B the
  drawing thread's work, D against C handing draws over): what contention for
  the caches and the memory bus costs the game's code. The drawing thread drops
  only whole frames (the mode changes at a flip, and the list reader sends a
  frame's first draw whole), so the frame after a phase is drawn right.
- **The GPU profile's times**: its timing thread now runs above its pixel
  thread on the system core (priorities 0x40 and 0xBF). In test 103 the pixel
  thread's work held the timing thread off and its notifications were timed
  late: frames seemed to take the GPU 100-240 ms, every two seconds, where the
  screen showed nothing of the kind (6 seconds with a frame over 90 ms in all
  the recordings).
- **The copy engine on the copy that happens**: the buffer copied every frame
  (a draw reading the buffer it draws into) is an off-screen one, never the
  screen, so test 103's engine copy never ran (its "1.4-1.9 ms less" was the
  windows' own difference). `transfer_copy` now takes an off-screen source
  too, ordered by a sync object the off-screen scenes take while the engine is
  in effect (`offscreen_sync`). Still off unless chosen ("Copy buffers with the
  copy engine"), tried by every GPU recording every other 5 s.
- Checked: the Vita files compile against stand-in SDK headers; the host
  tests. Not built with VitaSDK, not run.

## Test 104 (game code)

- **The kernel's monitor linked.** Test 103's log: "sceKernelPerfArmPmon: not
  in this build", though build.sh had found it in ScePamgr_stub and the
  library was linked: weak references (test 103's way of keeping it optional)
  do not pull members out of a static library, so the four calls stayed null.
  The port's CMake now asks the linker for them by name (`-u` for each, with
  the library); build.sh takes a stub library only if all four are in it. Only
  a link option changes.
- Test 103's map test: drawing off 42.18 ms a frame, the game thread 41.58;
  drawing on 48.13-48.34; the d012_pmu path still read PMUSERENR.EN as 0 in
  every phase.

## Test 103

The game code's tests 102 and 103 (below) merged with the renderer's tests 102
and 103 (below), both lines made on test 101. The renderer's three files
(gxm_renderer.cpp and .hpp, vita_platform.cpp) and its 28 half-precision
shaders (vita/shaders_embedded) are its own, unchanged; the game code's files
(pmu.hpp, timed_tests.cpp, build.sh, port-src/port/CMakeLists.txt) its own.
Also: the FFmpeg.cmake warning "PORTABLEKIT_FFMPEG=OFF: the game will have NO
MUSIC..." is not given when D012_VITA_FFMPEG_DIR is set (the Vita build brings
its own FFmpeg). Checked: the timed, geometry and GE version tests pass; no new
compiler message in the changed host files against the renderer's tree.

## Test 103 (renderer)

The screen copy by the copy engine, to try. Made on test 102.

- **Why.** A draw that reads the screen it draws on (an effect over the whole
  screen, once a frame on the map and in battle) reads a copy: the screen's
  scene ends and a scene draws the screen, read as a linear texture, into the
  copy surface (`gpu_copy`): 1.6-4.3 ms of GPU a frame in tests 98-101.
- **`transfer_copy`**: the same copy by GXM's copy engine
  (`sceGxmTransferCopy`, as VitaSDK's psp2/gxm.h has it): 960 x 544 32-bit,
  linear to linear, strides in bytes, after the screen's scene ends, ordered by
  the screen's sync object with SCE_GXM_TRANSFER_FRAGMENT_SYNC. If the engine
  refuses a copy, a shader copies for the rest of the run (said). In a GPU
  recording the copy is timed by its notification ("engine copy", no vertex
  work).
- **Off unless chosen** (Engine settings, "Copy the screen with the copy
  engine"): the ordering with the scenes before and after it is GXM's
  sync-object rule as the header gives it, not yet seen on the Vita. "Record
  GPU profile" turns it on and off every 5 s (on off off on on off off on) and
  ends with GPU busy ms a frame with each.
- Checked: the Vita files compile against stand-in SDK headers with the
  transfer declarations copied from VitaSDK's; the host tests. Not built with
  VitaSDK, not run.

## Test 102 (renderer)

The GPU profiler fixed; off-screen GPU work trimmed. Made on test 101.

- **The profiler, from test 101's log**: a second "Record GPU profile" during
  a recording restarted it (its summary lost) and is now refused, said once;
  a recording's first probe frame was one of the menu's frames (one scene) and
  probing now starts a second in; slow frames were laid out one every two
  seconds over 30 ms, and now every frame over 50 ms on the GPU (four a second
  at most), since short drops fell between; the probe frames stalled the game
  (a frame of 90-110 ms every two seconds while recording, which looked like
  the leaves' drops), and now the drawing thread only copies what a draw's
  pixels need (`record_probe_draw`: its vertices from the game's memory, its
  indices, clip matrix, scales and bones, 3 MiB a frame at most) and a pixel
  thread on the system core works them out (`gpu_pixel_thread`,
  `probe_draw_pixels`; the report waits for it). Test 100's shading is no
  longer switched on and off during a recording (measured: 2-16% less GPU
  time).
- **Pixels of triangles reaching behind the camera**: `clip_triangle_pixels`
  cuts a triangle at w = 1e-5 as the GPU does, projects it and cuts it to the
  target's rectangle, then takes the area exactly; tests 98-101 dropped any
  triangle with a vertex behind the eye (the leaves and ground around the
  camera) and approximated the rest by their bounds. Checked: a full-screen
  quad, one three times larger (522,240 pixels each), a half, one wholly
  behind (0), and one through the eye plane against a brute-force count.
- **Off-screen buffers at the height they use** (`offscreen_targets[2]`, 1024
  x 544; `Offscreen::low_frame`, `State::scene_short`): a 1024-wide buffer
  whose draws have kept above PSP row 272 (their scissor) for 60 frames is
  drawn with its top half only: a scene stores its whole target, and in test
  101 the render-to-texture buffer's three scenes a frame took 4.9 ms on the
  map (one of two tiny draws 0.9 ms). A draw that reaches lower marks the
  buffer and ends a half scene; the next is whole. Engine settings, "Off-screen
  buffers at the height they use". The profiler marks such scenes "top half".
- **The half-precision shaders come with the build**: the 28 compiled on the
  Vita (shaders.zip) are in vita/shaders_embedded (the 64 others in it were
  identical to those already there).
- Not done: the screen copy (1.6-4 ms a frame) reads the screen as a linear
  texture; no cheaper way found yet that is safe (sampling the screen while
  drawing it would read tiles already redrawn).
- Checked: the Vita files compile against stand-in SDK headers; the pixel
  function on its own; the host tests. Not built with VitaSDK, not run.

## Test 103 (game code)

- **The kernel's per-thread performance monitor**: with d012_pmu loaded and
  under *KERNEL, the counters' enable bit still read 0 on the game's core, so
  the kernel most likely keeps the monitor per thread and sets the bit back at
  each switch. The game now opens the kernel's own monitor for its thread
  (sceKernelPerfArmPmonOpen, SelectEvent for the six events, Reset, Start;
  each result logged, bound by symbol so as not to clash with the SDK's
  declarations) and, if the bit is then set, only reads the counters. build.sh
  finds the stub library that has sceKernelPerfArmPmonOpen (nm over the SDK's
  lib*_stub.a) and passes it to CMake (`D012_PERF_PMON_LIB`), which only links
  it: the calls are declared weak (null, and not called, without it), so no
  compile option changes. (As first packaged, a compile definition for every
  target made every generated unit compile again.) The d012_pmu path stays.

## Test 102 (game code)

- **The counters say what they see.** Test 101's log had neither its start
  message (`printf`: log.txt is fed from std::cout and std::cerr only) nor
  [pmu] phase lines, so the game read PMUSERENR.EN as 0 on its core:
  `d012_pmu` not loaded, or the bit reset by the Vita's kernel. Now: the start
  message through std::cout; the bit checked again every 60 frames while off,
  "[pmu] PMUSERENR.EN is set ...: the counters start now" when it comes on, a
  line if it is switched off again; and (on the Vita) every map-test phase has
  a [pmu] line, the figures or "no counters (PMUSERENR.EN was 0 ...)".
- Test 101's map test (no change to the game code against test 100): drawing
  off 35.08 ms a frame, the game thread 34.67; drawing on 41.08-41.27 (test
  100: 41.57 and 41.00; 47.07-47.78): a different scene, most likely.

## Test 101

- **Whether the counters are there, in the log**: at the first frame,
  `[pmu] the game core's performance counters are on` or `[pmu] no
  performance counters: PMUSERENR.EN is not set ...` (test 100's log had no
  [pmu] lines and nothing saying why). Test 100's map test without them:
  drawing off 41.57 ms a frame, the game thread 41.00 (test 98: 43.50 and
  42.79): test 95's list again; drawing on 47.07-47.78 (test 98: 49.03-49.69).

## Test 100

The game code's tests 97-100 (below) merged with the renderer's tests 97-100
(below), both lines made on test 96 (the renderer's on an earlier upload of
it: its vita/regenerate.sh lacked test 96's keep-unchanged-files fix, which
stays). Four files are the renderer's: gxm_renderer.cpp and .hpp and
vita_platform.cpp unchanged; hle_media.cpp takes both (the renderer's nine
added lines, the game code's performance counters read at the guest's flip).
Checked: the timed, geometry and GE version tests pass; no new compiler
message in the changed host files against the renderer's tree.

## Test 100 (renderer)

Cheaper shading on the GPU. Made on test 99. Only host files change.

(As first merged it did not build: gxm_renderer.cpp lacked
<psp2/io/dirent.h> for the shipped programs' listing, `sceIoDopen`; added.
The stand-in SDK headers the renderer was checked against declared it
everywhere, and now only there.)

- **Why.** Test 98's GPU profile in battle (45 probe frames): the GPU busy
  47 ms a frame, 2 idle; the stage and characters (the first screen scene)
  20.6 ms for 3.2 million pixels, 6.5 ns a pixel, nearly every draw blended,
  alpha-tested and textured; the effect layers 9.9 ms, 2.9 ns a pixel.
- **Half-precision colour maths** (`kFragmentSourceHalf`, variant key bit 16):
  the same pipeline with the colour in `half4`, the inputs and uniforms as
  the float program's, converted once; texture coordinates stay float. Half
  (11 significant bits) is finer than the 8 bits a channel the screen keeps:
  a colour within a step in 255 of the float program's. A variant the
  compiler will not take in half is built in float under its float name (so
  the programs that come with the build still serve), said once. The half
  version of every program that comes with the build is compiled on the
  first start, before the game begins (`convert_shipped_programs`: each
  frag_ file in app0:shaders not yet in the cache; "Compiling shaders (first
  start only)" on the status screen), and cached in ux0:data/D012/shaders;
  copied into vita/shaders_embedded they come with the next build. A
  variant the game needs that did not come with the build is compiled on
  first use, as before. Engine settings, "Half-precision shading".
- **Alpha tests that cannot change a pixel left out** (`alpha_test_needed`):
  a test of alpha at least 0 (passes everything), and a test of alpha above 0
  on a draw that adds its colour by its own alpha (source factor its alpha,
  destination factor one less its alpha or one, added) and writes no depth: a
  pixel of alpha 0 leaves the colour and alpha under it as they were. The
  discard costs on the SGX (it stops the GPU working out what is hidden).
  Tests above 4 (most of the stage and characters, which write depth) stay.
  Engine settings, "Leave out alpha tests that change nothing".
- **The GPU recording measures it**: 40 s now, with test 100's shading on and
  off in turn every 5 s (on off off on on off off on), and at the end GPU busy
  ms a frame with and without (`[gpu-probe] test 100's shading`). The map test
  cannot show it: the map's frames wait on the game, not the GPU.
- Not done: dividing premultiplied textures by alpha in the shader, which
  test 99's plan listed, has not been done since test 18 (bit 15 of the key is
  never set): nothing to take out. Off-screen surfaces sized to what is drawn
  in them (each off-screen scene about 1 ms) is its own change, next: a wrong
  size cuts an effect off.
- Checked: the Vita files compile against stand-in SDK headers; the shader
  source itself is compiled only on the Vita. The host tests as before. Not
  built with VitaSDK, not run.

## Test 99 (renderer)

The GPU profiler idle outside a recording. Made on test 98.

- **Why.** Test 98's title screen was black. Its log shows the title drawn
  and shown as in test 96: the same draws, every frame queued (no GPU finish
  at the flip, so not test 97's dialog path), the display callback putting
  them on the screen at the usual latency. The cause is not in the log. The
  one new thing running there was test 98's profiler: a pair of GXM
  notifications at the end of every scene, and a thread on the system core
  polling for them every 250 us while the GPU was idle (the title's GPU work
  is about 3 ms a frame).
- **Now** nothing of the profiler runs until "Record GPU profile (30 s)" is
  first chosen: no notification region set up, no thread, no notifications
  on scenes, no `[gpu]` lines. A recording starts the thread (once) and
  puts notifications on its scenes; when it ends they stop and the thread
  sleeps 20 ms a turn (`g_recording`). The recording gives what test 98's
  did: `[gpu]` lines, heavy frames scene by scene, and the probe frames.
- Checked: the Vita files compile against stand-in SDK headers only; the host
  tests as before. Not built with VitaSDK, not run.

## Test 98 (renderer)

A GPU profiler. Made on test 97. Only host files change.

- **Why.** Test 95's battle: in some stretches the GPU took 40-105 ms a frame
  from the flip (10-20 elsewhere), the display queue filled, the drawing
  thread waited at the flip and the game in sceGeListSync (up to 17.8 ms a
  frame): the spikes are the GPU's. Nothing in the renderer's lines (all
  counted on the CPU) moved with them: draws, vertices, scenes and off-screen
  draws were as in light frames.
- **Every scene's GPU time** (`SceneRecord`, `gpu_profile_thread`): each scene
  ends with two GXM notifications (`sceGxmEndScene`), the scene's sequence
  written as its vertex and its fragment work are done; a thread on the
  system core waits on them in order (`sceGxmNotificationWait`) and notes the
  time of each. A scene's GPU time is its fragments done less the later of the
  scene before's and its own submission. Kept for the screen's scenes (and
  which of them), each off-screen buffer and the copy surface, with the
  scene's draws, batches, vertices, blended, alpha-tested, textured and
  CPU-vertex draws, and whether it loads and stores depth. `[gpu]` lines every
  5 s: busy and idle ms a frame, by kind and by off-screen buffer, and how
  long before its fragments a scene's vertex work is done; a scene-by-scene
  `[gpu] heavy frame` line for a frame over 30 ms (one every 2 s at most).
- **"Record GPU profile (30 s)"** (SELECT menu): a probe frame every two
  seconds, in which each draw's triangles are worked out on the CPU as the GPU
  transforms them (`draw_pixels`: a GPU-vertex draw through its own uniforms,
  position scale, bones and clip matrix, `raw_clip_position`; a CPU-vertex
  draw from its prepared vertices) and their pixels summed (each triangle's
  area times the share of its bounds on the target; none for a triangle at or
  behind the eye). `[gpu-probe]` lines: the frame's GPU ms against its
  pixels, each scene's, and the 15 batches covering the most pixels with
  their blending, alpha test, texture (size, format, filter, function), fog,
  colour doubling, depth test and write, skinning and target.
- Checked: the Vita files compile against stand-in SDK headers only (now with
  GXM's notification calls); the host tests as before. Not built with
  VitaSDK, not run.

## Test 97 (renderer)

One fix. Made on test 96. Only host files change.

- **A dialog's background no longer comes out torn.** The start-up autosave
  warning showed grey below a ragged line in test 96. The port's dialogs dim
  the game's last picture behind them (`take_dialog_background`, from
  `gxm::last_picture`), copied while the game's frames still draw. Since test
  94 a frame drawn while the game's picture was not shown went into the
  display queue, so the display buffers went round and the GPU drew a new
  frame into the buffer being copied. Behind a dialog (`vita::dialog_is_open`)
  a frame is drawn into the back buffer and the GPU finishes it at the flip,
  as up to test 93; behind the status screen frames are still queued (test
  94's reason: the drawing thread no longer waits at every flip there).
- What test 96's log measured: its two changes (repeated draws grouped in the
  pipe, the pipe's indices kept by each side) took the list reader 26.3 to
  23.4 ms a frame and the drawing thread 33.6 to 32.6 on the map (in battle
  the list reader 18.4 against test 95's 25.8, other moments of battle); frame
  time no different (B against A 0.15 ms/frame slower, +/- 0.65): the map's
  frames wait on the game's code (drawing off 43.5-43.8 ms a frame, drawing on
  48-49).
- Checked: the three Vita files compile against stand-in SDK headers only;
  the host tests as before. Not built with VitaSDK, not run.

## Test 100 (game code)

- **The Cortex-A9's performance counters** (`host/bench/pmu.hpp`): the game
  thread reads the cycle counter and six event counters of its core once a
  frame (from the guest's flip; 32-bit differences into 64-bit totals) and
  the map test reports each phase's per-frame figures in a `[pmu]` line:
  cycles, instructions (event 0x68) and instructions a cycle, cycles stalled
  on the instruction cache (0x60) and on the data cache (0x61), instruction
  and data cache refills (0x01, 0x03), branches mispredicted (0x10). User code
  may use the counters only with PMUSERENR.EN set: the kernel plugin
  `d012_pmu.skprx` (`port-src/port/vita/pmu_plugin`, built by `build.sh`,
  copied beside the VPK by the .bat files) sets it on every core and nothing
  else. Without it, PMUSERENR (always readable) is 0 and the counters are not
  touched.
- Why: the generated code runs about 9.8 ARM instructions a guest instruction
  in about 11 cycles (test 97's line tables, the counting build) and three
  cuts in executed instructions did not cut time; what the core waits on was
  inferred, not measured. The counters measure it.
- `build.sh`: `GENERATED_OPT` (default 2) sets the generated code's
  optimization level (`s` for -Os); `GENERATED_TUNE` (default
  -mtune=cortex-a9).

## Test 99 (game code)

- **Test 98's measurement:** with every function of the main executable
  whole in locals the game code was no faster: 43.5 ms a frame on the map with
  drawing off (game thread 42.8), against test 95's 41.7-42.4; battle 43.1 ms
  of game code (median). Its line tables: about 11.5 M ARM instructions a
  frame in the 13 hottest units against test 97's 12.1 M (block labels and
  exits 13.6% instead of 18.2%, stack accesses about 13%): fewer instructions,
  no less time. Back to test 95's list (`vita/perf/gen_env.sh`).
- **The game code compiled for the Cortex-A9** (`-mtune=cortex-a9`, by
  `build.sh` through `PSPRECOMP_GENERATED_TUNE`; `GENERATED_TUNE=` turns it
  off): test 98's ELF says "Tag_CPU_name: 7-A", so GCC scheduled for a generic
  ARMv7-A core. Tuning changes only which instructions and in what order, not
  what the code computes (VFPv3 has no fused multiply-add).
- The hand-written 0x08867FEC stays.

## Test 98 (game code)

- **Every function of the main executable kept whole in locals**
  (`PSPRECOMP_FUNCTION_LOCALS=@all` in `vita/perf/gen_env.sh`; the generator
  now takes `@all`; the overlays keep block mode, `regenerate.sh`,
  `D012_OVERLAY_FUNCTION_LOCALS`). Why: test 97's line tables (the ARM code of
  the 13 units that run 80% of the map, weighted by the map's block counts)
  put about 18% of the executed instructions at block labels and exits: block
  mode reloads the registers a block uses at its label (`PSPRECOMP_RELOAD_GPRS`
  on 499 of 526 labels of unit 0103) and stores the changed ones at its exits.
- The measurement in full (13 units, map): about 12.1 M ARM instructions a
  frame for 1.24 M guest instructions, 9.8 each (prefix-only helper code,
  which almost never runs: 3,544 prefix settings a frame against 142,000 VFPU
  operations, left out); guest memory access about 30%, block labels and
  exits about 18%, VFPU/FPU helpers about 16%, bit_cast about 7%, sqrt/asin 3%,
  calls 3%, the guest's own operations and branches the rest.
- **0x08867FEC by hand** (`native_08867FEC` in
  `vita/natives/d012_hot_natives.hpp`, hooked by `apply_hot_natives.py`): the
  angle between two vectors (normalize both, dot product, 0 / pi / the VFPU's
  arc cosine). The same to the bit as the generated code, by the rules of the
  first native (the same float operations in the same order, every register,
  the VFPU, the compare flags, the FPU condition and the stack bytes as the
  original leaves them; the VFPU's matrix 0 kept in locals and written back
  once). Checked by `vita/natives/tests/native_tests.cpp` against the
  generated body itself (`reference_08867FEC.inc`): 200,138 cases, chosen
  (zero, parallel, opposite vectors; angles near 0, 45, 135 and 180 degrees;
  denormals, -0, infinities, NaN) and random, all four paths, 0 differ; and by
  the difftest of unit 0024 (2,000 states, both modes). On a PC: 82.6 ns a call
  as generated, 65.3 ns by hand (1.26x); its cost is mostly asinf and two
  square roots. On the map: 281 calls a frame.
- Measured and dropped (docs/GENERATOR2.md): interprocedural register
  summaries at calls (`tools/register_summaries.py`; 90% of the map's calls
  could use one, but the hot functions' code barely changed) and entry stubs
  at the dispatch (much worse). Both stay in the generator, off.
- Checked: all 113 units compile; units 0107, 0103, 0099, 0037, 0038, 0012,
  0002, 0051, 0053, 0091, 0036, 0102 and 0046 identical to test 97's in the
  difftest at -O0 in both modes (1,075 functions; 0091's no-chain mode differs
  now and then in 0x08972194 between two copies of test 97's own code too: the
  harness, not the change); the interpreter tests (block, vita-function,
  vita-inline, with hooks) pass with the generator used.

## Test 97 (game code)

- **VFPU locals off** (`PSPRECOMP_VFPU_LOCALS_FUNCTIONS` empty in
  `vita/perf/gen_env.sh`; the list kept there in a comment). Test 96's log: on
  the map the game code took 43.5-43.8 ms a frame with drawing off, against
  test 95's 41.7-42.4; its ELF's eight hottest VFPU functions had 6% more
  instructions, 32% more VFP memory accesses and 40% more stack spills than
  test 95's (24-59 VFPU locals beside the FPU's, for the Cortex-A9's 32
  single-precision registers). The generator's fixes, tags and the fuzz test
  stay; the game code is test 95's again (the generator without the list gives
  it byte for byte).
- Test 96's log also: the renderer's pipe work took the list reader from
  25.5-25.9 ms a frame working to 22.2-23.8; with the game code the limit, the
  frame did not follow. The warning screen at the start showed a gray area in
  its black background in test 96; this build tells apart the renderer (still
  there) from the VFPU locals (gone).
- This build regenerates the overlays for the first time on the Vita (test
  89's never got there: `game/` held only EBOOT.ELF).

- `LINE_TABLES=1 ./build.sh`: line tables (-g1) in any build, the same code,
  so the ELF maps the Vita's instructions back to the generated C++ (until
  now only block-sampling builds had them). Switching it on or off makes every
  unit compile once.

## Test 96

The game code's test 96 (below) merged with the renderer's test 96 (below),
both made on test 95. No file changed on both sides; the renderer's seven are
its own, unchanged; BUILD.txt, this file and the build number merged by hand.
Checked: the timed, geometry and GE version tests pass; no new compiler
message in the changed host files against the renderer's tree.

## Test 96 (renderer)

The renderer's new design, part 1: the pipe carries draws in groups; and the
settled renderer switches gone. Made on test 95. Only host files change. (An
earlier test 96, the pipe's indices below made on test 94 without test 95's
source, was withdrawn; this replaces it.)

- **Why.** Test 95's battle recordings: about 3,500 draws a frame, the list
  reader about 7 us and the drawing thread 8-11 us a draw; 39.3% of the list
  reader's busy time handing draws over, one pipe item a draw.
- **Repeated draws grouped in the pipe** (`PipeItem::follow`, up to 16): the
  list reader keeps the last draw item open (`g_open`), and a repeated draw
  the renderer needs nothing of but its vertices (GPU vertices, no indices,
  no bones; the state of the draw before) joins it as a 12-byte follower: its
  vertices, their count and size, its primitive (gpu::gxm never reads a
  draw's addresses or prim count). Any other item, and the reader stopping
  (the end of what the game has written so far), hand the open item over
  first (`ge_pipe_close`, in `pipe_slot` and after `GeState::execute`). The
  drawing thread draws the item, then each follower as the repeated draw it
  was (`draw_followers`: `submit_repeat` with the item's state). Engine
  settings, "Repeated draws grouped in the pipe" (back on at every start),
  hands over an item a draw instead. The renderer's line counts the draws
  "handed over as followers".
- **The pipe's indices on cache lines of their own** (`GePipe`): head
  (written by the reader), tail (written by the drawer) and the two waiting
  flags shared one line, each side writing one index and reading the other at
  every item; now 64-byte gaps keep each on its own line, whatever the
  allocation's alignment.
- **Each side keeps a copy of the other's index** (`g_tail_seen`, `head_seen`),
  read again only when the ring looks full or empty; a copy can only lag, so
  it can only make the ring look fuller or emptier than it is. Orderings as
  before. Engine settings, "Pipe indices kept by each side".
- **Bones into the pipe only for skinned draws**: every GPU-vertex draw copied
  at least one bone (48 bytes); both renderers read bones only when the vertex
  type has weights.
- **The settled switches gone**, from the Engine settings page and the code:
  vertex buffers uncached (and in video memory), the depth buffer in video
  memory, the repeat path, triangle lists two at a time, the state in pieces,
  the NEON vertex copy, state versions by change, repeated draws' fields up
  front, joining their own batch at once (tests 81-94). Each was measured; what
  each made the default is now the only way (the NEON copy, measured no
  different from memcpy, stays as it ran). The buffers' memory can still be
  moved by the renderer test (`RenderMemory`); `GeState::set_version_by_change`
  stays for its test.
- **"Test renderer changes"**: A test 95's renderer, B test 96's, C B with an
  item a draw, D B reading the indices at every item; A B C D D C B A, 30 s
  each. The gaps between the indices are in all four.
- Checked: a two-thread replica of the pipe's index protocol under
  ThreadSanitizer (an 8-slot ring kept full and empty in turns, the timed
  waits, the wake every 32 items): 300,000 items in order and whole, no race;
  `timed_tests_tests` (the new table, and test 95's status lines);
  `gxm_geometry_tests`; `ge_version_tests`. The Vita files compile against
  stand-in SDK headers only: not built with VitaSDK, not run.

## Test 96 (game code)

VFPU registers in locals, for the 20 functions with the most VFPU work on the
map (inlined helpers counted in their callers): `PSPRECOMP_VFPU_LOCALS_FUNCTIONS`
in `vita/perf/gen_env.sh`. Their bodies go through the element passes, and
their VFPU registers live in local variables; every VFPU call stores back and
reloads only the elements it may read and write.

- **Fault 1, fixed:** `mfv`/`mtv` with a register number of 144 or more (no
  register: reading gives 0, writing does nothing) were left as run-time calls
  inside an expression, which the VFPU-locals lowering refuses. The generator
  now writes their effect directly (`set_gpr(rt, 0)`; nothing).
- **Fault 2, fixed:** in a segment holding an inlined callee's labels, a sync
  line below one of its forward jumps marked locals clean although the jump's
  path never ran it; 0x08867FEC returned a stale VFPU value (vf1 0.7071
  instead of -1, its inlined 0x089A4520). Syncs in such segments no longer
  mark anything clean (stores may repeat; none is missed). Today's code (no
  VFPU locals) has no sync in such a segment: it is byte-identical.
- **Tags instead of reloading everything:** each VFPU call is tagged with what
  it may read (every element of the matrix of each source register: a source
  prefix's swizzle reads any of a register's four lanes) and write (the
  destination's lanes); the out-of-line helpers vx2i, vocp, vh2f, vrot,
  vminmax, vi2uc and vmmov are tagged too. Element reloads at calls in the 20
  functions: 1,442, against 17,627 with everything reloaded (the earlier
  "transposed register" explanation was wrong: `lanes()` matches the
  runtime's layout; fault 2 was the cause). `PSPRECOMP_VFPU_SYNC_ALL=1`
  restores reloading everything.
- **The fuzz test** gained callers and leaves (a forward branch and two exits,
  the shape of 0x089A4520), the configurations `vita+inline` and
  `vita+inline+vfpu-locals` (the game's settings, whole functions in locals and
  calls inlined), the rule the generator assumes (a VFPU prefix is consumed
  before any call, jump, return or branch: the game's 543 prefixes in code all
  are, 7 in a branch's delay slot; the 5 others found lie in data past the last
  code), validation over 8 cases (both paths of a leaf's branch). Without the
  fault 2 fix it finds an extra difference with VFPU locals; with it, seeds 1-4
  give the same results with and without VFPU locals, every difference a NaN
  payload (directly or carried into a number by vt4444, vt5551, vt5650, vh2f,
  vs2i, vus2i or vf2iu).
- **The library calls** for vasin, vsin, vcos stay: on the map 454, 163 and 60
  executions a frame, under 0.4 ms a frame at 444 MHz even at 300 cycles each;
  an approximation would compute other results than the interpreter and the
  PSP. vsqrt, vrsq, vrcp, vdiv are single VFP instructions already.
- **Faster builds after a regeneration:** `vita/regenerate.sh` keeps every
  file whose contents did not change as it was, its time included, so the
  build compiles only the units that really changed (a new time on every file
  had all 113 main units and every overlay unit compiled again). It says how
  many files were new or changed and how many were kept.
- **Correction:** test 89's overlays never reached the Vita: `game/` held only
  EBOOT.ELF, so each regeneration kept the old (test 71) overlay corpora. Test
  89's 3 ms on the map came from elsewhere (most likely the renderer's state
  handover in the same build), not from the overlays.
- Checked: the nine units that change (0001, 0002, 0024, 0036, 0038, 0103,
  0104, 0107, 0109) compile and are identical to test 95's in the difftest at
  -O0 in both modes (801 functions); without the list the generator gives test
  95's code byte for byte; the interpreter tests and the runtime suite pass.

## Test 95

The game code's test 95 (below; and its test 94, the status screen) merged
with the renderer's test 94 (below), both made on test 93. The renderer's
seven files that only it changed are its own, unchanged; four files changed on
both sides (timed_tests.cpp and .hpp, vita_platform.cpp, timed_tests_tests.cpp)
take both: the renderer's patch applied to them with line offsets only, every
line it adds is present and the status screen's code is intact (its
vita_platform.cpp change is two Engine settings). BUILD.txt, this file and the
build number merged by hand. Checked: the timed, geometry and GE version tests
pass (the status lines' and the profile test's checks among them); no new
compiler message in the changed host files against the renderer's tree.

## Test 94 (renderer)

The renderer's rework, stage 2: repeated draws in fewer steps. Only host
files change.

- **Why.** Test 93's battle recordings: 3,450-3,800 draws a frame, four in
  five through the repeat path, the drawing thread 8-11 us a draw, its
  largest stages comparing with the batch (8.3%) and handing a draw over
  (7.7%); the game waiting 1.5-14 ms a frame in sceGeListSync for the
  renderer to reach the end of its list.
- **A repeated draw's own fields at the front of its pipe slot**
  (`gpu::DrawFields`, `PipeItem::fields`): its primitive, addresses, counts,
  raw vertices and bones pointer, written by the list reader beside the
  item's kind instead of where they lie in the slot's DrawCall (the primitive
  at its start, the raw vertices and bones pointer some 900 bytes on). The
  slot is written on one core and read on another, so every cache line the
  drawing thread touches comes from the other core: five or six for a
  repeated draw, now two or three. Full draws are as before (their state goes
  in pieces, test 89). The reader decides per item (`PipeItem::compact`).
- **A repeated draw joins the batch made with its very state without
  comparing it** (`emit_draw`; `Batch::epoch`, `g_repeat_epoch`): each time a
  full draw keeps its state for the repeat path the epoch moves on, and a
  batch made or joined with a state carries its epoch; a repeated draw of
  that epoch joins it after checking only room and its uniforms (a skinned
  draw's bones). Only `flush_batch` and `emit_draw` touch the batch, and both
  keep the epoch right. The batch census and NO_BATCHING still compare.
- **No GPU finish behind the status screen**: a frame drawn while the game's
  picture is not shown (the status screen, a dialog) goes into the display
  queue like any other (the display callback leaves it off the screen); it
  made the GPU finish before, the drawing thread waiting at every flip (up to
  31% of its time in test 93's log). Frames that draw only off-screen still
  finish the GPU, and are now counted ("frames drawing only off-screen" in
  the renderer's line).
- **The list reader's stages** (`gpu::ReaderStage`, `[reader]` lines):
  reading commands, filling in a draw's state, its indices, its vertices,
  handing it over, waiting for room in the pipe, as shares of its busy time.
- Engine settings: "Repeated draws' fields up front" and "Repeated draws join
  at once" (back on at every start). "Test renderer changes": A test 93's, B
  test 94's, C B with the fields in their state, D B comparing with the
  batch; A B C D D C B A, 30 s each.
- Checked: `gxm_geometry_tests` (the fields through the slot's front as
  `copy_draw_fields` puts them, 5,000 at random; the earlier cases);
  `ge_version_tests` (with the reader's stage marks in); `timed_tests_tests`
  (the new table). The Vita files compile against stand-in SDK headers only:
  not built with VitaSDK, not run.

## Test 95 (game code)

- **Eight more functions kept whole in locals** (`PSPRECOMP_FUNCTION_LOCALS`
  in `vita/perf/gen_env.sh`): from test 93's battle profiles 0x08950C58 (0.56
  ms a frame of own time) and 0x0889DDBC (0.51); from test 89's map profile
  0x08867FEC (1.54), 0x088768D0 (0.91), 0x0880CAB4, 0x0880C838, 0x089594E4,
  0x088A82D8. 0x088D17F4 (battle, 1.14) is listed too but changes nothing: it
  is the second entry of 0x088D16F4's function (`recomp_unit_4120`), already
  kept whole, so its cost was already under the retention (21 addresses, 20
  bodies).
- Checked: exactly the seven units holding the eight functions change (0002,
  0024, 0028, 0038, 0041, 0083, 0085); they compile; the difftest finds each
  identical to test 94's at -O0 in both modes (530 functions); the interpreter
  tests' whole-function configurations (with and without hooks) match.
- Where the remaining cost is (test 93's ELF, the battle's ten hottest
  functions): register spills to the stack in the largest functions (about
  2,400-3,000 stack accesses in 0x088D16F4 and 0x089B2DE8: ARM has about 13
  registers for the guest's 31); VFPU registers read and written in memory
  (about 700-1,070 VFP memory instructions in 0x089B2DE8, 0x0889DDBC,
  0x089B1994: what VFPU locals remove); calls to out-of-line helpers
  (destination-prefix writes; asinf/cosf for vasin/vcos; 90 calls in
  0x08950C58). 0x089B1994 is 9,269 instructions, as in test 81.

## Test 94 (status screen)

- **The status screen shows the timed tests**, in place of the renderer's two
  lines (gpu vtx; render core 2), which the log still has: the test running,
  its step and phase, seconds into the phase and about how many are left
  ("Test: world map test, step 4/7 drawing core on, GPU draws off, 9/30 s
  (about 111 s left)"), or that none is; and the last result, blue when a test
  finished, red when it discarded a phase, kept until the next test starts.
  `bench::test_status(now)` (timed_tests.hpp; the record is written on the
  drawing thread under a mutex, read on the status screen's; the clock is the
  renderer's, sceKernelGetProcessTimeWide). Checked by
  `tests/timed_tests_tests.cpp`.
- Test 93's log: six CPU profiles. In the four before the map mark the most
  own time is in the main executable, as on the map (0x089B1994 2.20 ms a
  frame, 0x0889DC30 1.24, 0x088D17F4 1.14, 0x0889BEB0 1.05, 0x088D16F4 1.03,
  0x089B2DE8 0.92), none in the battle overlay; 0x088D17F4 and 0x08950C58 are
  not on the whole-function list yet.

## Test 93 (renderer)

The renderer's rework, stage 1: state versions that move only with the
state. Only host files change.

- **Why.** Test 89's log: the drawing thread about 10 us and the list reader
  7-9 us a draw in the heavy scene (3,600-3,900 draws of about 12 vertices),
  most of it work on state that had not changed. Every state command moved
  `state_version` (`GeState::handle_command`), and the world matrix's fast path
  moved it for each of its 12 words, though games set most of their state
  again before every draw, to the values it has. A draw whose version had
  moved was filled in afresh (`fill_draw_state`), handed over as a full draw
  and worked out again by the drawing thread; only one with the draw before's
  version took the repeat path (test 88) and the shortcuts after it.
- **Now** a command moves the version when it changes its register's value;
  a palette load, a texture flush and a block transfer when written, whatever
  they hold (they act); a matrix data word when the value it stores changes
  (by bits: `store_float`, `store_matrix_word`), the matrix number commands
  never (they only move a write index). `material_version` and
  `environment_version` likewise move only on a change. `program_version` is
  as before.
- **Checked:** `tests/ge_version_tests.cpp` (new, in CMake): random display
  lists written as games write them (state set again before each draw,
  matrices uploaded again, palettes loaded, textures flushed, bones) through
  two GeStates, one as the renderer runs it and one that fills in every
  draw's state afresh (`GeState::set_fill_every_draw`, for tests): every one
  of 60,000 draws over 20 seeds made with the same state, byte for byte;
  draws keeping the draw before's version 6.5% before (exactly as test 92,
  with the switch off), 17.7% now. Two deliberate faults (matrix words that
  never move the version; a material colour that never does) each fail all 20
  seeds. `timed_tests_tests` runs the new A/B table. The Vita files compile
  against stand-in SDK headers only: not built with VitaSDK, not run.
- Engine settings, "State versions by change" (back on at every start),
  turns it off: every state command moves the version, as up to test 92.
  "Test renderer changes": A test 92's, B test 93's, A B B A, 30 s each.

## Test 92

- **The VFPU fuzz test, finished** (`PortableKit/tests/vfpu_fuzz/run.py`):
  - `--minimize CONFIG` shrinks every function that differs in CONFIG: its
    instructions become nops one at a time, each nop kept while the function
    still differs, until taking out any remaining one makes it agree. Each
    round tries every candidate of every function at once, as separate
    functions of one program; the state is saved after every round, so a run
    with the same `--keep` folder continues where it stopped (and reuses the
    folder's built objects and tools).
  - `--explain` (after `--minimize`): for each minimal difference, the values
    that differ in its first differing case, the interpreter's and the
    generated code's (`VFPU_FUZZ_DUMP` makes the driver print every value).
  - `--nan-canonical`: every NaN counts as one NaN (`VFPU_FUZZ_CANON_NAN`).
  - `--game-dir DIR`: how often each mnemonic occurs in the game's executable
    segments (EBOOT.ELF and the overlay files), beside each minimal difference.
  - A generator failure is reported with psp_recomp's own message.
- **Its findings** (seeds 1-3, 40 functions of 20 instructions, 40 cases):
  - Block mode and the Vita's settings, today's code: 25 of 40 functions
    differed from the interpreter (seed 1); minimized, every one is a NaN
    whose sign or payload differs (vdot, vtfm, vqmul, vhdp, vcrsp, vmscl...),
    never a number. On the host an operation keeps the first operand's NaN
    payload, so which one survives follows the operand order the compiler
    chose: the differences change from build to build (12 of the 20 minimal
    groups did not differ in a rebuild). With NaNs counted as equal, 2, 1 and 5
    functions (seeds 1, 2, 3) still differ: each, minimized and explained, is a
    NaN's bits carried into an ordinary number by a bit-packing instruction
    (vt4444, vt5551, vt5650, vs2i, vus2i, vf2iu, vsrt), all of which occur 0
    times in the game's code. No arithmetic difference otherwise.
  - With VFPU locals for every function, psp_recomp fails: `PSPRECOMP_VFPU_LOCALS:
    a VFPU call inside an expression: ctx.gpr[11] = (ctx.vfpu_scalar_bits(179u));`
    (an mfv whose register number is past 127). To be fixed with the
    VFPU-locals fault found in 0x08867FEC before VFPU locals go into a build.

## Test 91

- **The status screen's log** shows a timed test's `complete` line and its
  result lines (`... against ...`, the block samples' saved line) in blue, and
  a `DISCARDED` phase in red.
- **The VFPU fuzz test** (`PortableKit/tests/vfpu_fuzz`: `filter.cpp`,
  `driver.cpp`, `run.py`): random VFPU code (instructions chosen evenly by
  mnemonic among the words the decoder takes for supported VFPU instructions;
  loads and stores through a0 into a data area), every configuration's
  generated code against the interpreter, digests of every register, the VFPU
  control registers and the data area. An encoding the interpreter refuses (a
  size the instruction has not) is replaced until every function runs. Its
  first run (seed 1, 40 functions of 20 instructions, 40 cases): block mode
  and the Vita's settings differ from the interpreter in 25-26 functions, and
  generating with VFPU locals for every function fails; being looked into.

## Test 90

- **The CPU profile alone, anywhere** (`request_cpu_profile_here`; SELECT
  menu, "Record CPU profile (30 s)"): 5 seconds settling, then 30 seconds of
  play recorded with the call chain kept, drawing on, as the map test's last
  phase (and discarded the same way if the game stops in it), then
  `[cpu-profile-test] complete`. In test 89's log the map test's profiled
  phase was discarded because the Settings menu opened in it (448.5 s); the
  rule was right. Checked by `tests/timed_tests_tests.cpp`.
- **The renderer's state handover** (`draw_geometry_loan.hpp`): the run-time
  fallback for a state larger than its 64 pieces, which could not run (the
  state is part of a 952-byte DrawCall), is now a compile-time check,
  `static_assert(sizeof(DrawCall) <= StateDelta::kMaxBytes)`; GCC had warned
  about the dead branch's memcpy.

## Test 89

The game-code line's test 89 (the overlays regenerate; below) merged with the
renderer's test 89 (below), both made on test 88. The renderer's ten changed
files are its own, unchanged; BUILD.txt, this file and the build number merged
by hand.

## Test 89 (renderer)

Test 88 (the public tree) with two changes to the drawing thread. Only
PortableKit files change.

- **Why.** Test 88's log (all on the world map, about 2,540 draws a frame):
  the repeat path took 1,562 draws a frame and the drawing thread's own time
  fell 2.8 ms (43.1 to 40.2 with both of test 88's changes; frame time within
  the noise, the map's frames waiting on the game: 47.7 of 51.6 ms its own
  code). The drawing thread then: handing a draw over 14.7% of its time, its
  uniforms 11.2%, copying vertices 10.0% (1,390 KiB a frame, some 270 MB/s),
  its texture 8.9%, listing triangles 6.1%. The game waited about 2 ms a
  frame in sceGeListSync.
- **A full draw's state crosses in the pieces that changed**
  (`gpu::send_state` / `gpu::take_state`, `draw_geometry_loan.hpp`). The state
  is DrawCall from `through` on (plain data, checked at compile time), in
  32-byte pieces: the list reader keeps a copy of what it last sent and writes
  into the slot only the pieces that differ, with a bit for each; the drawing
  thread copies those into its own state, which therefore stays what the
  reader's copy is. The fields every draw carries (a DrawLite's) go every
  time. The copy is marked invalid where the DrawLite check already is (a flip,
  the end of a list): then every piece goes. Before, the whole state (some
  920 bytes) was written into the slot on one core and copied out on the
  other. Test 66's geometry loan (never on: it measured nothing) is gone, as it
  read a slot's whole state. Engine settings, "Hand over only changed state"
  (back on at every start), sends every piece instead.
- **Vertices copied with NEON** (`gpu::copy_vertices`, `gxm_geometry.hpp`): 64
  bytes at a time as four 16-byte loads then four stores, the source asked for
  256 bytes ahead. The same bytes as memcpy. Engine settings, "Copy vertices
  with NEON", turns it off.
- **"Test renderer changes"**: A test 88's renderer, B test 89's, C B with the
  state handed over whole, D B with memcpy; A B C D D C B A, 30 s each.
- Checked: `gxm_geometry_tests`: the state in pieces through a ring of three
  reused slots (20,000 full draws, repeated draws and flips at random; the
  drawing thread's state the reader's, byte for byte, after every draw; 4.9
  of 29 pieces a full draw), the NEON copy's loop against memcpy (every size
  to 1,100 bytes at every misalignment, nothing past the end; a desktop runs
  it with 16-byte memcpys for the NEON loads and stores), and the earlier
  index lists and handoff; `timed_tests_tests` (the new table, each change's
  own difference despite drift); the environment inventory. The three Vita
  files compile against stand-in SDK headers only: not built with VitaSDK,
  not run on the Vita.

## Test 89 (overlays)

- **The overlays regenerate too.** `vita/regenerate.sh` now generates the
  battle, menu and extra overlays and LIBSUPPREACC.PRX from the disc's files in
  `game/` (OVL_BATTLE_APP.ELF, OVL_MENU_APP.ELF, OVL_EXTRA_APP.ELF,
  LIBSUPPREACC.PRX), each with its seed file and dispatch calls through
  `overlay_meta.py --recompile`, into a fresh `vita/work` that replaces the old
  only when all of it succeeded; an overlay whose file is absent keeps its
  corpus. The fingerprint covers the overlay files and `overlay_meta.py`.
- The overlays were test 71's code: inlining (battle 3,387 call sites, menu
  2,259), the return-only fix, loop locals and the call path reach them now,
  and the battle overlay compiles 0x08B563B0 (test 86's one interpreted
  address): 89,281 entries, the old 89,280 plus it. Every corpus has the old
  one's function seeds, units and entries.
- Checked: the four files' identities (base, size, hash) match the corpora's
  names; all 98 battle, all menu, extra and suppreacc units compile; battle
  units 0087 and 0088 generated without inlining are identical to the old
  corpus's at -O0 in both modes (92 functions); inlining itself is checked by
  the main executable's difftests and the interpreter tests. On a public tree
  with only EBOOT.ELF and the four files in `game/`, `regenerate.sh` gives these
  four corpora and test 86's main code exactly.
- `update-d012-build.bat` copies the four overlay files from beside it too.
- Fixed before release: `regenerate.sh` ended without a word on a tree that
  already had overlay corpora (the loop keeping corpora not regenerated left a
  failed test as its status, and `set -e` ended the script there). Those tests
  are `if` statements now, as is every other one, and a trap names the line and
  command of any failure (`regenerate: FAILED at line N: ...`). Checked: on a
  tree with the old corpora it regenerates all four identically to the verified
  ones; a broken run says where it stopped and leaves `vita/work` as it was.

## Test 88

The public source tree (the game-code line's tests 87 and 88) merged with the
renderer's test 88 (made on test 86: its two test 87s below). The renderer's
nine changed files are its own, unchanged; the public tree's are its own;
BUILD.txt, this file and the build number merged by hand. The game code is
test 86's.

## Test 88 (renderer)

The two test 87s merged: the renderer's repeat path (and look-ups that keep
their last answer) and its triangle lists two indices at a time. They were
made on test 86 apart, in two branches of one conversation sharing a
workspace, both called test 87, and the second overwrote the first's
archive. Both entries follow. The game code is test 86's.

- **Merged as:** the repeat path's `submit_draw` / `emit_draw` split, with the
  triangle-list branch's end of a draw (`triangle_list_fast` under its switch,
  the "listing triangles" stage, the per-primitive counts) in `emit_draw`, so
  both full and repeated draws use it. The reading ahead stays removed (the
  triangle-list branch had kept it). Engine settings has both switches:
  "Reuse the state of repeated draws" and "Triangle lists two indices at a
  time" (both on, back on at every start).
- **"Test renderer changes"** (the triangle-list branch's name and its
  build-set table, 30 s phases): A test 86's renderer (neither change), B test
  88's (both), C B without the repeat path, D B with lists index by index, in
  the order A B C D D C B A, about 4 minutes. B against C and against D are
  each change alone, the tightest comparisons; B against A both together.
- Checked: `gxm_geometry_tests` (3,415 cases: both list makers against test
  80's, and the handoff); `timed_tests_tests` runs the four-configuration test
  on a simulated game (each change's own difference measured despite a drift
  of 3 ms a minute, the settings put back); the environment inventory. The
  three Vita files compile against stand-in SDK headers only (not built with
  VitaSDK): neither change has run on the Vita.

## Test 87 (renderer, repeat path)

The drawing thread's work per draw, for the heavy scenes. The game code is
test 86's.

- **Why.** In test 86's heavy scenes the drawing thread, not the game, set
  the frame time: 434 s, 62.8 ms frames, drawing thread 57.7 ms, game 37.4,
  list reader 34.1 (about 5,000 draws a frame, some 11 us each); 1,334 s,
  82.2 ms, 70.2, 41.0, 48.0. There most of a draw's time went before any
  vertex was copied: its programs 12%, handing it over 10%, comparing with
  the batch 10%, entering it 8%, copying 8%.
- **Repeated draws reuse the state worked out for the draw before**
  (`submit_repeat`). A DrawLite from the list reader has the previous draw's
  `state_version`: the same state in everything but its vertices, indices
  and bones. Its target, programs, texture, blending, depth, scissor and
  fragment uniforms are what `submit_draw` worked out for that draw (kept in
  `g_repeat`, as `Emit`); only its bones (`gpu_uniforms`, as before) and its
  geometry are taken. Only for GPU-vertex draws (always triangles, lists,
  strips or fans: their state does not depend on which), of the same vertex
  size; anything else, and any draw when nothing is kept, goes through
  `submit_draw` from the drawer's copy of the state, as before. What is kept
  is dropped by every full draw (and kept again by a GPU-vertex one that is
  drawn), at a flip, and where the last draw's memo was already dropped (an
  off-screen surface grown, render textures cleared). The rest of a draw is
  now `emit_draw`, shared by both. Test 86's log: 27-35% of draws keep the
  previous draw's state in the heavy scenes (texture and palette addresses,
  GE 0xA0 and 0xB0, change for most of the others). The renderer's
  per-frame line counts them ("... more through the repeat path").
  Engine settings, "Reuse the state of repeated draws" (back on at each
  start), turns it off.
- **The four program look-ups keep the last answer** (`variant_for`,
  `fragment_program_for`, `gpu_variant_for`, `gpu_program_for`): the draw
  before's programs, nearly every time, without a hash-map look-up (a 64-bit
  division on this CPU, and a walk to the node). None of them is ever
  released, so a kept pointer stays good.
- **A draw to the same shown buffer as the draw before, in the same frame,
  skips the look-ups in the drawn (up to 32) and shown buffer lists**
  (`g_enter`); dropped when a block transfer adds to the drawn list and at a
  flip.
- **The reading ahead is gone** (test 83; test 86: 0.36 ms/frame slower
  +/- 0.73), with its setting.
- **"Test renderer memory"** has five configurations, A B C D E E D C B A, 20
  s each: A test 80's, B test 87's, C B without the repeat path (next to B,
  so that comparison is the tightest), D vertex buffers uncached alone, E the
  depth buffer in video memory alone (test 86's C and D). Test 86's E
  (vertex buffers in video memory, never had the room) and F (reading ahead)
  are gone.
- Checked: the index lists and the handoff (`gxm_geometry_tests`);
  `timed_tests_tests` runs the renderer test on a simulated game (the moves in
  the new order, the settings put back, a configuration short of memory
  marked, each change's own difference measured despite a drift of 3 ms a
  minute); the environment inventory. gxm_renderer.cpp, hle_media.cpp and
  vita_platform.cpp compile against stand-in SDK headers only (not built with
  VitaSDK): the repeat path has not run on the Vita.

## Test 87 (renderer, triangle lists)

Test 86 plus a renderer change and measurements; the game code is test 86's.

- **What test 86 showed** (log_1, at the world map). The renderer-memory test,
  all twelve phases as asked: uncached vertex buffers 3.83 ms/frame faster
  than cached (+/- 0.66; halves +3.95, +3.71), the depth buffer in video memory
  3.67 faster (+/- 0.65; halves +3.92, +3.41); together 59.08 to 51.82
  ms/frame. Reading ahead: no difference in frame time (0.36 slower +/- 0.73),
  though it halves the drawing thread's "handing a draw over" (14-16% of its
  time without, 7-8% with) and the drawer still idles 13-15%. Vertex buffers
  in video memory: no better than uncached (0.14 slower +/- 0.64), and did not
  all fit. The map test: drawing on 51.6 and 52.9 ms/frame, off 44.4; the
  game thread ran 47.6 and 47.0 ms a frame drawing, 43.5 not: about 4 ms of
  the difference is the game's code slower, about 3 ms the game waiting.
- **Triangle lists two indices at a time** (`gpu::triangle_list_fast`,
  `host/gpu/gxm_geometry.hpp`): a strip's list repeats every two triangles,
  (0,1,2, 2,1,3) + base + k, three 32-bit words a pair; a list without
  indices counts up two at a time; with indices, two added at once. Each 16-bit
  half wraps on its own (`lane_add`), so the lists are the same as before to
  the index, even for a game's index past its draw's vertices. Engine settings
  "Triangle lists two indices at a time" (on; back on at every start) puts the
  one-by-one lists back. On a desktop x86 both take the same time; the A9 is
  what decides.
- **Measured:** the drawer's "copying vertices" stage is now two: "copying
  vertices" (the memcpy) and "listing triangles"; and every 150 frames a line
  gives the GPU-vertex draws a frame by primitive and with or without indices,
  the KiB of vertices copied and the indices listed.
- **The SELECT menu's renderer test is now "Test renderer changes"**: each
  build sets the configurations it compares (the table in
  `host/bench/timed_tests.cpp`); the order and time follow the table. Test
  87's: A test 86's renderer, B test 87's (only the lists differ), A B B A,
  30 s each, about 2 minutes. The memory configurations are settled and gone
  (the table's comment keeps their results).
- Checked: `tests/gxm_geometry_tests.cpp` compares the new lists with test 80's
  one-by-one code on 3,415 cases (every primitive, with and without indices,
  around and past the block size, every starting alignment, bases up to 0xFFFF
  and indices anywhere in 0-0xFFFF), the same to the index, under
  AddressSanitizer and UBSan; `timed_tests_tests` runs the new table on a
  simulated game (the switches in order A B B A, the settings put back, the
  difference measured despite drift). The three Vita files compile against
  stand-in SDK headers only, with test 86's warnings.

## Test 88 (public tree)

- **The game code regenerates itself.** `vita/regenerate.sh`, run by
  `build.sh` before every build, keeps a fingerprint (file contents, not
  times) of everything the generated code depends on: the generator's source,
  `vita/perf` (settings, seeds, hints, hooks), the post-processing and
  `vita/natives`, and `EBOOT.ELF` (`$D012_GAME_DIR`, by default `game/` in
  the tree). When it differs, it builds `psp_recomp` with the host's compiler
  and regenerates into a fresh folder that replaces `vita/work/generated` only
  once every step succeeded, so no file of an older generation is left.
  Without `EBOOT.ELF` it builds with the code there is (saying so), or stops
  with instructions when there is none. `REGENERATE=0` skips it, `=1` forces it.
  Checked: run on the public tree with the game's EBOOT.ELF, it gives test 86's
  113 units exactly; a second run, and one after touching a file without
  changing it, find the code up to date.
- `update-d012-build.bat` (sent beside the tree): mirrors the archive's source
  into /root/d012 (source files no longer in it are removed; vita/work, build,
  build-tools and game never touched), copies EBOOT.ELF from beside the .bat
  into /root/d012/game, builds, and copies the VPK back.

## Test 87 (public tree)

The public source tree. Nothing from the game and no console keys are in it.

- **Keys from a file.** Without `PortableKit/host/crypto_keys_builtin.cpp`,
  `portablekit_add_game` links `host/crypto_keys_file.cpp`, which reads the
  player's keys file (the desktop app's format; `<PREFIX>_KEYS`, else
  `ux0:data/D012/keys.txt` on the Vita) and logs `[keys] N keys from <path>`.
  The framework's own tests take the same choice; the desktop key-file test
  (which compiles the built-in keys under other names) is built only where they
  exist. Checked: a file with the 17 published keys loads equal to the built-in
  ones; bad lines and lengths are reported and skipped; no file gives null.
- **The hand-written functions' header** moves to `vita/natives/`;
  `apply_hot_natives.py` puts it beside the generated code (and `--check`
  says so when it is missing or out of date).
- **`build.sh`** says to generate the game code first when there is none.
- **README** (`port-src/port/vita/README.md`): "Preparing your own files" (your
  US ISO, `EBOOT.ELF` dumped by PPSSPP, the keys file), the exact generation
  commands of the main executable. `LICENSE` (MIT) and a `.gitignore` that keeps
  game files, keys, builds, logs and saves out of commits.
- The battle overlay's seed file gains 0x08B563B0, which test 86's log showed
  interpreted in battle (it takes effect when the battle overlay is
  regenerated).

## Test 86

- **Tail jumps inlined.** A `j` to a short function the inliner accepts is
  emitted as that function's code, its exits returning to the caller's caller
  (`ctx.pc = $ra; return`), which is what the tail jump amounted to.
- **A jump to a shared return-only exit counts as an exit** inside an inlined
  function, as `jr $ra` does: 0x089A132C (a case block of the switch at
  0x089A12FC, ending `j 0x089A1500`) is now inlined at its 19 call sites,
  1,408 executions a frame on the map.
- 7,810 call sites of 1,365 functions; 35 units change.
- Checked: the changed units compile; the difftest finds unit 0103 identical
  to test 85's at -O0 except two functions that tail-jump to 0x089A132C, an
  internal entry of another function that the harness answers instead of
  running (its chain table holds function starts only), so those are covered
  by the interpreter: `tests/loop_locals/programs.py` gains `f_tailer` and
  `f_tailee` (a tail jump into a function whose exits are jumps to a shared
  return-only block, also called by jal), inlined at both sites, and every
  configuration matches the interpreter; the runtime suite passes.

## Test 85

Test 83 (game code: inlining with branches) merged with the renderer's test
84 (made on the renderer's test 81: its tests 83 and 84 below). The renderer's
seven changed files are its own, unchanged; the game-code files and the
generated code are test 83's; BUILD.txt, this file and the build number merged
by hand.

## Test 84 (renderer)

Test 83 plus two renderer fixes. The game code is test 80's.

- **The depth buffer's video memory is kept for the whole run.** In test 82
  the renderer-memory test moved the depth buffer to main memory (A), video
  memory freed by it was taken by the copy surface, and every later move back
  failed (B and D ran NOT IN EFFECT). Test 83 left more room (40 MiB of
  textures) but anything made meanwhile could still take it. Now the depth
  buffer's video memory, once had, stays reserved while the buffer is in main
  memory, and the move back reuses it; the main-memory copy is given back when
  the buffer leaves it. Costs nothing in normal play (the buffer stays in video
  memory); during a main-memory phase 8 MiB of video memory sits idle.
- **Failed allocations are logged three times a buffer, then every 1,000th**,
  with the count (`gpu_alloc`; test 83 throttled only the copy surface). A
  block whose address or GPU mapping fails is now given back (it was kept,
  unused).
- Checked: test 83's checks again (index lists, `timed_tests_tests`); the three
  Vita files compile against stand-in SDK headers only.

## Test 83 (renderer)

Test 82's log (test 81's code, built as 82). The game code is test 80's.

- **What test 82 showed.** The renderer-memory test, grouped by what was in
  effect: cached vertex buffers 58.96 ms/frame (5 phases, 58.6-59.6),
  uncached 56.13 (4 phases, 55.5-56.4): uncached is 2.8 ms/frame faster, and
  the game thread's own run time falls 2.3 ms (53.98 to 51.72), so it is the
  game's code running faster: contention for the cache the cores share.
  The depth buffer was never compared: once test A had moved it to main
  memory, video memory had no 8 MiB left for it (B, D and E ran NOT IN
  EFFECT), and E's vertex buffers found no room either. The log ends 0.5 s
  before the summary line.
- **The cause, a test 81 regression.** The texture memory took 64 MiB of video
  memory at start; with the depth buffer there too (8 MiB), the 4 MiB copy
  surface for a draw that reads the buffer it draws into found no room: on the
  world map that draw (one a frame) was left out, and the allocation was tried
  four times a frame and logged each time (19,704 lines). When test A freed
  the depth buffer the copy surface took its place.
- **Texture memory 40 MiB** (was 64; 32, 24 and 16 if there is not that much).
  The most the textures have held in any log is 6.7 MiB, and a full arena
  evicts what has not been used lately. Video memory now has room for the
  depth buffer, the copy surface, the off-screen surfaces and (test E) the
  vertex buffers together.
- **A copy surface that cannot be made is tried again only every 300 frames.**
- **The drawing thread reads ahead** (Engine settings "Drawing thread reads
  ahead", on by default, back on at every start). In test 82 it was busy 53.5
  ms of a 59 ms frame and the game waited about 4 ms a frame on it (1.3 in
  test 78): faster game code has made it the other bottleneck. While it draws
  one item it asks memory for the next ones: for the item after next the few
  lines every draw item reads, for the next item all of its state when it is a
  full draw and its vertices and indices (up to 4 and 2 KiB). "Handing a draw
  over" (15%) and "copying vertices" (16%) were mostly waits on those reads.
- **"Test renderer memory" has six configurations** (about 4 minutes): A test
  80's, B test 83's (uncached, depth in video memory, reading ahead), C and D
  one memory change each from A, E vertex buffers in video memory, F B without
  reading ahead; order A B C D E F F E D C B A. The summary gives each
  configuration and the one-change comparisons: C against A (uncached), D
  against A (depth in video memory), B against F (reading ahead), E against B
  (video-memory vertex buffers); configurations that ran other than asked are
  marked. Its start line says to wait for the "complete" line.
- Checked: `timed_tests_tests` runs the test on a simulated game whose frame
  time each change shortens by a set amount, drifting 3 ms a minute, E short
  of video memory: the moves in order, the settings put back, E marked, every
  comparison measures its change exactly. The index-list tests pass. The
  three Vita files compile against stand-in SDK headers only.

## Test 83 (game code)

- **Inlining with branches.** A callee may now have forward branches (and
  `j`, likely branches) within itself and several `jr $ra` exits: its code is
  emitted at the call with labels named for the call site (`IL<n>_<address>: ;`,
  on a line of their own statement so that the lowering keeps them inside the
  caller's block), each exit going on at the return address. Jumps are written
  `{ if (true) goto ... }` so that the lowering does not drop the code after
  them as dead; jumps to the inlined code's own labels are not wrapped with
  stores (same block). Forward-only keeps the lowering's straight-line
  register bookkeeping a superset on every path.
- **The $ra check reads the emitted code** (it writes register 31 or not)
  instead of the decoded rd/rt fields, which are not destinations in every
  format (`addiu sp, sp, -16` decodes with rd = 31); anything that calls into
  the runtime (other than guest memory accesses) still is not inlined.
- 7,768 call sites of 1,354 functions (test 82: 4,834 of 794); on the map
  17,319 of 31,311 calls a frame no longer happen (test 82: 11,868). None is
  referenced by the port.
- Checked: all 113 units compile; the difftest finds units 0103, 0104, 0105,
  0107, 0108, 0109 and 0110 built together (594 functions, callers with their
  callees) identical to test 82's at -O0 in chain mode;
  `tests/loop_locals/programs.py` gains `f_branchy` (forward branches, two
  exits, writing delay slots, called in a loop), which is inlined in the
  inlining configurations, and every configuration run matches the
  interpreter; the runtime suite passes.

## Test 82

The two test 81s merged: the game-code test 81 (inlining, the slimmer direct
call path; its generated code) and the renderer test 81 (made on test 80:
buffer placement, the geometry handoff, texture prefetch, the game-thread
measurement, "Test renderer memory"). Their files did not overlap except
BUILD.txt, this file and the build number; every other file is one side's
own, unchanged. `docs/environment.md` regenerated from the merged code (it
lacked the game-code test 81's `PSPRECOMP_INLINE_CALLS`).

## Test 81 (renderer)

The renderer's memory, made on test 80 (its game code). Merged into test 82.

- **Why.** Tests 77 and 78's map tests: with drawing on the game's own code
  takes about 11 ms a frame longer (48.8 to 59.8 ms in test 77) while the game
  waits on the renderer only about 1.3 ms; of that, about 7.6 ms comes with the
  drawing thread's work and about 4.5 ms with the GPU's draws (test 78:
  53.8, 61.4, 65.9 ms/frame). Test 77's block samples show the slowdown spread
  over the whole game (blocks with no memory accesses at all 1.29x, the rest
  1.14-1.24x; the battle overlay's code 1.62x). Not yet known: whether the
  game's code runs slower (cache, memory) or its thread loses its core; the
  game-thread measurement below tells them apart.
- **Vertex and index buffers uncached** (were cached main memory). The renderer
  only writes them and the GPU only reads them; cached, every line written was
  first read in and sat in the second-level cache the game's core shares.
  Indices are made in a 1 KB block and copied over a block at a time
  (`host/gpu/gxm_geometry.hpp`).
- **The screen's depth buffer in video memory** (was main memory): on the map's
  split frames the GPU stores and loads all of it at every split, about 15 MB a
  frame. Frees about 8 MiB of main memory.
- **Both can be moved while the game runs, no env.txt.** Engine settings has
  "Vertex buffers uncached" (with "In video memory" under it) and "Depth
  buffer in video memory": taken at the next flip, between scenes, once the
  GPU has finished (as 4x anti-aliasing is); back to the defaults at every
  start. A move makes the new buffers before freeing the old where there is
  room, and leaves things where they were when there is none (logged).
- **SELECT menu: "Test renderer memory"** (about 3.5 minutes on the map): five
  configurations, A test 80's (cached, main), B test 81's (uncached, video),
  C uncached only, D video-memory depth only, E vertex buffers in video memory
  as well, drawn 20 s each in the order A B C D E E D C B A, so that a steady
  drift weighs alike on every comparison. Measuring starts a flip after each
  move. Each phase gets a `[render-memory]` line (marked NOT IN EFFECT when the
  memory asked for could not be had), then a summary: each configuration's
  ms/frame and game-thread time, and B-E against A with the two halves and a
  rough margin. The Settings page's choice comes back at the end.
- **No second copy of a draw's geometry on the drawing thread:** it takes the
  slot's vertex and index buffers by swapping (`gpu::take_draw`,
  `host/gpu/draw_geometry_loan.hpp`); the slot gets the drawer's old buffers.
- **Texture sampling** asks for its reads ahead (a preload a cache line, eight
  samples ahead): the same words read and hashed, the waits on memory overlap.
- The unused index sequence buffer (128 KiB of main memory) is gone.
- **Measurement:** each `[map-draw]` phase line ends with the game thread's own
  run time a frame and how often other threads and interrupts took its core
  (`sceKernelGetThreadInfo`). Run time up with the ms/frame: the game's code runs
  slower. Run time flat while the ms/frame rises: its thread is kept off its core.
- Checked: `tests/gxm_geometry_tests.cpp` (new) checks the index lists against test
  80's on 415 cases (strips, fans and lists, around and past the 1 KB block,
  every starting alignment) and the handoff; `timed_tests_tests` checks the new
  report in all six phases, and runs the renderer-memory test on a simulated
  game (frame time set by the configuration, drifting 3 ms a minute, E short
  of video memory): the moves in order, the settings put back, E's phases
  marked, and every difference from A measured exactly despite the drift. gxm_renderer.cpp, hle_media.cpp and
  vita_platform.cpp compile against stand-in SDK headers only: not built with
  VitaSDK. `docs/environment.md` regenerated (it lacked test 79 and 80's
  variables).

## Test 81 (game code)

- **Guest-level inlining** (`PSPRECOMP_INLINE_CALLS`, 40 in gen_env.sh): a
  `jal` to a short straight-line function in the main executable (no branch or
  call, at most N instructions ending in `jr $ra` and its delay slot, nothing
  writing $ra, no hook in it, not a native, an import or a dispatch-call
  target) is emitted as that function's own instructions after the call's
  delay slot, then a jump to the return address. 4,834 call sites of 794
  functions; on the map 10,187 of 31,311 calls a frame (test 71's counts),
  including all the hot vector helpers (0x089A38E0, 0x089A3A44, 0x089A3868,
  0x089A38A8, 0x089A3BC8, 0x089A3FB8). None is referenced by the port.
- **The direct-call path** (`invoke_function_direct`): one combined test for
  the fast path, the rare cases (observers, a replacement at the target, the
  depth limit) out of line in `direct_call_cold`; the depth and current-function
  bookkeeping as plain statements instead of RAII guards, whose destructors put
  an exception landing pad at every call site; the profiler branches unlikely.
  Same work, same order of effects (the starvation boundary reads neither).
- Checked: all 113 units compile; the difftest finds units 0103, 0104, 0105,
  0107, 0108 and 0109 built together (515 functions, callers with their
  callees) identical to test 80's at -O0 in chain mode, with the inlining and
  with the new call path; `tests/loop_locals/run.py` gains `vita-inline` and
  `vita-inline+hooks`, which match the interpreter; the runtime suite passes.

## Test 80

- **Whole-function register retention, per function.**
  `PSPRECOMP_FUNCTION_LOCALS` lists functions (matched by a label at a listed
  address) that are lowered with the whole-function data flow instead of block
  mode: no reload at any label, registers stored back only at calls, exits,
  syncs and the dispatcher. gen_env.sh lists the 12 consistently hot map
  functions; in 0x089B1994 the reloads at labels go from 86 to 0.
- **Hooks under it:** an observing hook stores the locals before it runs, and
  a replacing hook reloads before it resumes at a label (a label no longer
  reloads there). `tools/apply_hooks.py` writes the same text. Redundant but
  harmless in block mode; the game has no hooks at present.
- Checked: the 10 changed units compile; the difftest finds units 0107, 0024,
  0103, 0037, 0038, 0109 and 0002 (595 functions) identical to test 79's at
  -O0 in both modes (and 400 trials each of 0x089B1994 and 0x089B2DE8);
  `tests/loop_locals/run.py` has whole-function configurations
  (`vita-function`, `vita-function+hooks`), which match the interpreter; the
  runtime suite passes.

## Test 79

- **Return-only blocks.** A fixed jump to a block that is only `jr $ra; nop` is
  emitted as the return (`ctx.pc = $ra; return`), and a call to one as a jump
  to the call's return address. The function analysis made such blocks
  functions of their own when only jumps reached them: 0x089A12FC, a 22-case
  switch, ends each case with `j 0x089A1500`, its shared return, and each pass
  became a cross-function call and return, 1,661 times a frame on the map (test
  77's samples: 1.49 ms in that block). 0x089A12FC then calls nothing and the
  leaf inliner copies it into its callers. 42 units change.
  `PSPRECOMP_NO_RETURN_BLOCKS` turns it off.
- **Test 78's direct entry and early return are off** (`PSPRECOMP_FAST_CALLS`
  turns them on): measured slower on the map (drawing on 65.6-65.9 ms/frame
  against test 76's 63.1-63.9, drawing off 53.8 against 49.9-50.6); they raised
  stack spills in small hot functions (0x089A4520: 3 to 15).
- Checked: the 42 changed units compile; the difftest finds units 0103 (the
  switch), 0024, 0080 and 0035 (427 functions) identical to test 76's at -O0
  in both modes, with calls to return-only blocks answered as they behave (they
  return, changing nothing); `tests/loop_locals/run.py` and the runtime suite
  pass (its cross-unit chaining test now gives its target a delay-slot
  instruction, since a bare `jr ra; nop` target is now a plain return).

## Test 78

- **Cheaper returns and calls.** Test 77's block samples, joined with test
  71's block counts by guest address, gave the Vita's cycles per execution of
  every block on the map (drawing off, 43.7 ms of main-executable game code):
  blocks ending in a return (`jr $ra`) took 13.0 ms a frame at ~227 cycles
  each, blocks making a direct call 8.8 ms at ~246, against ~41 cycles for a
  plain block. A return went through the unit's LOCAL_DISPATCH (every register
  reloaded, the target looked up among the unit's entries, never found for a
  return) before leaving; a call entered the callee through it too. Now:
  - a `jr` whose target is outside the unit's entry range leaves at once
    (`ctx.pc` set, registers stored, return), exactly what the long way ended
    in (13,733 such jumps);
  - entering a unit at entry 1, its first entry (what direct calls pass), goes
    straight to that label (12,168 units and leaf copies).
- `count_blocks.py --sample` marks the build as sampling, so the SELECT menu no
  longer offers "Count guest instructions" there (test 77 offered it, and its
  counts were all zero).
- The block sampler (test 77) stays in the normal build, inert without a table.
- Checked: all 113 units compile; the difftest finds units 0103, 0107, 0037 and
  0024 (421 functions) identical to test 76's at -O0 in both modes;
  `tests/loop_locals/run.py` and the runtime suite pass with the new generator.

## Test 77 (block-sampling build)

Test 76 with `count_blocks.py --sample` applied to `vita/work`: every block
stores its number in `CorpusRuntime::current_block_` (a volatile store) as it
starts, at its fast label too, and again after any call it makes. The map
test's drawing-on and drawing-off phases sample it every millisecond and save
each block's samples (`block_samples_<n>.bin`) with the busiest blocks in
`[block-samples]` lines. `build.sh` turns on line tables (`-g1`) for a tree
with sampling.

## Test 76

- **Loops without their switch.** `PSPRECOMP_LOOP_LOCALS=always` (gen_env.sh's
  default now): every jump within a loop region takes the fast path, with no
  `fast_loops_` check and no slow path compiled beside it; every way out stores
  the whole loop-carried set. Test 75 measured the switchable code's slow path
  at 82.8 ms/frame on the map, though it stores what block mode stores (test 71:
  65 ms): compiling both paths into one function cost 17 ms. Its fast path ran
  at 65.5-66.9 ms, no faster than test 71. This build answers whether the fast
  path alone is. The loop A/B is gone from the menu (its "old" side was never
  the old code); the timed-test code for it stays, tested on the host.
- **Test 66's experiments removed:** native angle, native map records,
  borrowed geometry, map path profile, their hooks, menu switches and checks
  (`vita/tests/hot_natives`). Measured on and off, none changed the frame time.
  `vita/perf/hooks.txt` is empty; the mechanism stays.
- **The renderer's batch census** (tests 64-65) runs only with
  `D012_BATCH_CENSUS`: it costs work on every draw otherwise.
- **The map test:** logs a `[bench-config]` line as it starts (build, batching,
  overlay preload), and reports a phase in which the game stopped for a second
  or more (the menu, a dialog, a load) as DISCARDED. The SELECT menu tells the
  watchdog it is open, so it reports no freeze for it.
- Checked: all 113 units compile; `tests/loop_locals/run.py` passes in every
  configuration including the fast-only ones; the difftest finds units 0107,
  0099 and 0037 identical to plain block mode; the runtime suite,
  `tests/unaligned_tests.cpp` and `tests/timed_tests_tests.cpp` (with a new
  check of the discarded phase) pass.

## Test 75

Test 74 with the loop slow-path fix below, and the main corpus regenerated
with it (`vita/work/generated`: 112 of 113 units change; the overlays do
not). Checked before shipping, on the game's own code: the regeneration
pipeline reproduces test 74's corpus exactly when run with test 74's
`psp_recomp`; with fast paths taken out, all 113 regenerated units are plain
block mode's text (`block_mode_text` now also unwraps `{ goto ...; }` and
`{ return; }`, which the game's code has and the test programs did not); the
difftest finds unit 0107 (0x089B1994, 0x089B2DE8) identical to plain block
mode at -O0 with fast loops on and off; `tests/loop_locals/run.py` (every
configuration, including the setting changed 1,001 times inside calls),
`tests/unaligned_tests.cpp`, `tests/timed_tests_tests.cpp`, the runtime suite
and `vita/tests/hot_natives/run_test66.py` (native and generated, fast loops
on and off) pass.

- **The loop A/B's "old" side is plain block mode again.** With
  `fast_loops_` off, test 73's loop code still stored a region's whole
  loop-carried register set at every jump between its blocks (at
  `L_089B1B4C` in unit 0107, 20 registers where block mode stores 4), so the
  A/B compared the new loops with a slower baseline than test 72's code. Now
  a slow jump stores only what its block wrote, and a way out of a loop
  stores the loop-carried rest only while fast loops are on. On the test
  program the code run with fast loops off has 181 store sites, as block
  mode has, against 446 before.
- This relies on `fast_loops_` changing only inside a call (the A/B applies
  it in `sceGeListEnqueue`); its comment in `corpus_abi.hpp` says so.
- **New checks in `tests/loop_locals/run.py`:** loop-locals code with its
  fast paths taken out must be block mode's code, text for text; and
  `toggle_hooks.txt` changes the setting inside a call from a loop about a
  thousand times per run, compared with the interpreter. The test hooks name
  labels (`@h_loop`) instead of addresses.

## Test 74

Fixes from the review of test 73. Same game code as test 73, except that the
hooks are back in units 0024 and 0107.

- **The map switches work again.** Test 73's loop locals changed the
  generated text that `apply_hot_natives.py` matched, so the map hooks were
  never inserted. "Native map records" and "Profile map paths" did nothing
  while the menu and `[bench-config]` showed them on. The hooks are now
  described in `vita/perf/hooks.txt`; the generator inserts them
  (`PSPRECOMP_HOOKS_FILE`) and `apply_hot_natives.py` does the same for this
  pre-generated corpus.
- **Replace hooks store every register local before the native runs.** The
  test 66 hooks read `ctx` directly, which inside a fast loop region (the map
  hook's label is in one) would see stale values.
- **A missing hook can no longer pass silently.** `build.sh` refuses a corpus
  without the hooks. A switch whose hook is missing is labelled "(not in this
  build)" and cannot be turned on, and `[bench-config]` lists which hooks are
  present.
- **The loop A/B runs old, new, new, old.** A steady drift no longer favours
  one side. Each phase is timed from the first flip after the game thread has
  switched, and the report adds the per-second spread, a rough margin and
  both halves.
- **The timed tests moved out of the renderer** into
  `PortableKit/host/bench/timed_tests.cpp`, which is tested on a desktop with a
  simulated clock. The game thread no longer calls into the renderer to apply
  the loop setting.
- **Generator: the loop-region analysis has no round cap.** It always
  converges, and passing the theoretical bound is an error. The summary reports
  the number of regions and the most rounds any function needed.
- **New host tests (no game needed):**
  - `tests/loop_locals/run.py`: every register-locals mode with fast loops on
    and off, compared with the interpreter, plus hooks.
  - `tests/unaligned_tests.cpp`: the inline LWL/LWR/SWL/SWR against
    `GuestMemory`.
  - `tests/timed_tests_tests.cpp`: the timed tests on a simulated clock.
- **The build number is one constant;** this changelog replaces the build
  banner.
- **Scripts:**
  - `build.sh` quotes its options.
  - `setup-wsl.sh` can pin vdpm (`VDPM_REF`) and records the commit it used.
  - `gen_env.sh` has no machine-specific game path.

## Test 73 and earlier

The test 73 build banner, which had become a running list (newest first):

- generator: every loop keeps its registers in locals across its blocks (48,811 jumps
- A/B in the SELECT menu)
- LWL/LWR/SWL/SWR inline
- benchmark switches without static guards
- save lists: open without reading every picture (one directory listing, pictures read when shown), kept text by recency, nearby rows drawn ahead, a place of its own for each list
- map test: comparison phases without call tracking, drawing on twice, profiles after
- counting build registers its table and counts only with counters set up
- nothing drawn behind a dialog
- map test adds a GPU-off phase
- call tracking only while profiling
- counting build support
- CPU profile of the guest call chains in the timed map test
- the drawer is woken every 32 draws or for what the game waits on, not every draw
- timed Vita drawing-skip test
- live benchmark switches
- angle and geometry A/B, map path profiling
- textured draws batch at last: the batch recorded another sampler encoding than the one compared, so no textured draw ever joined
- NO_BATCHING=1 turns it off
- -Wshadow on the port's own sources, every shadowed name renamed
- VFPU saturation clamps inline, no fminf/fmaxf calls
- batch census and drawer handoff measured
- sparse overlay parking survives the battle overrides
- overlay switches park and restore only the slots in use
- the menu and battle modules load in the background at start
- movies: RGBA from the decoder, 32-bit textures straight to video memory
- palette loads and texture flushes that change nothing no longer block state reuse
- save list held until the game moves on
- env.txt switches
- off-screen memory only grows: a size change no longer waits for the GPU or clears the picture
- reports which GE commands stop draws reusing state
- off-screen surfaces sized to their buffers: 512 square 1 MiB, depth buffer per size in video memory
- movies on the hardware decoder
- disc reads interleave per 1 MiB
- savedata worker and renderer threads survive errors
- game code: guest registers kept per block, no auto-vectorizing, 32-bit call counter
- heap: no direct table out to suppreacc, parked slots reused, disc cache 8 MiB, heap in [cores]
- pipe slots free their draw memory once drawn
- disc reads bounded to guest RAM in 1 MiB pieces
- renderer threads survive out-of-memory
- oversize index spans skipped
- faster SAS mix, worker priority 0x60
- pacing restarts 30 ms behind
- unchanged fragment uniforms and texture not re-bound

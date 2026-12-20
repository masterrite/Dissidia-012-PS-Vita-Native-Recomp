# 0x0880EA20: what it does (plan.md: "find out what it does first")

Swing bones: the secondary-motion physics of a character's chains of bones (hair, cloth, accessories). The
world map calls it 5 times a frame (once per character); a call costs about 409k cycles, 13% of the game
thread with what it calls, and only about 5% of its time waits on memory: it is instruction-bound.

Callers: 0x088061BC (then 0x08805A38) and 0x088281CC (a tail of a small wrapper). Both return or call on
without reading VFPU registers, so the VFPU's scratch state at the return is not a result.

## Arguments

- a0 = `C`, the swing controller:
  - +0..+8 a wind vector (xyz);
  - +12 wind strength, +16/+20 a range (random gusts: lo, hi);
  - +24 count and +28 table (20-byte entries: bone id at +2, offsets at +4/+8/+12) used by 0x0880C31C;
  - +32 `n`, the number of nodes; +36 a 64-byte-per-node table (+6: a gust slot index);
  - +48 a table of 16-byte vectors written by 0x0880C31C;
  - +52 `nodes`, n records of 368 bytes (below);
  - +56 gust slots (24 bytes each) and +62 (signed byte) their count;
  - +60 a "reset" flag (cleared here), +61 a "first frame" flag (cleared at the end).
- a1 = `M`, the model (bone lookups: 0x089B0E78 by id, 0x089B0F98 parent, 0x089B1224 world matrix,
  0x089B11B4 local matrix (rotation part), 0x089B11CC set the world matrix).
- a2 = `O`, the owner (character): 0x08838300(O) is its frame step (a field chosen by flags, else
  scaled by a constant); O+816 its 4x4 root matrix; O+132 a height.

## A node (368 bytes, `nodes + 368 * i`)

- +0 position (xyzw), +16 a 3x4/4x4 offset matrix, +80 rest local rotation (4x4), +144 an extra rotation
  source, +208 a direction, +224 the previous position, +240 the parent's position, +256 velocity,
  +268 (w of velocity) set to 1;
- +336 "initialized" (byte), +337 "rebuild local rotation" (byte), +338 "collide" (byte), +339 (signed
  byte) collision count;
- +342 parent node index (int16, -1: the parent is the bone's parent bone);
- +344 the node's definition (bone id at +0; flags at +24..+27; a height offset at +28);
- +348 its limits (stiffness at +0/+4; three damping factors at +8..+16);
- +352 the node's length; +356 (int16) a state; +360 an angle limit.

## The frame

1. `dt = step(O) / 60` (0x08838300).
2. If `step(O) <= 0` (paused): for each node, rebuild its bone matrix from the parent's current matrix and
   the node's rest offset, keep its position on a sphere of the node's length around the parent, aim the
   bone (0x0880CAB4) and write it to the model; store previous and parent positions. Then return.
3. Else:
   - if the reset flag (C+60) is set, `dt = 0`; clear it;
   - 0x0880C31C: refresh C+48's vectors from the model (one matrix product and one transform each);
   - root matrix and its rigid inverse;
   - if the wind strength (C+12) is above 0: advance each gust slot (C+56, C+62 of them): a slot whose
     time has run out draws two numbers from the game's random generator (at 0x09AF8B00, the
     multiplier 214013, increment 2531011: the C library's rand) for a new target strength and length;
     its value eases toward the target;
   - for each node: the parent's position (the parent node's, or the parent bone's world translation);
     on the first frame (C+61) place it at its length along its rest direction;
     - if not yet initialized (+336 == 0): settle it once (an angle-limited placement with Rodrigues'
       rotation, then aim the bone), mark it initialized; next node;
     - else: integrate: gravity/drift (+208 through the parent's matrix, 0x08868128 and 0x088684FC when
       flagged), velocity (+256) times dt, gravity, 4.9 dt^2 (0x409CCCCD), then the
       length constraint (normalize the parent-to-node vector, scale by the length);
     - new velocity from the displacement / dt, plus 9.8 dt (0x411CCCCD) times the gravity direction;
     - wind (C+56's gust slot, if the node is not flagged out) scaled by dt;
     - 0x0880C430 (stiffness toward the rest pose), 0x0880C5A4 (collisions, if +339 > 0),
       0x0880D370 (angle limits), 0x0880C838 (if +338: collision with the ground plane);
     - a floor at the owner's height (O+132 + the node's offset), unless a global mode says otherwise;
     - 0x0880CAB4: aim the bone from the parent's position at the node's (the axis-angle rotation that
       turns the rest direction onto the current one), compose with the rest matrices, write it;
     - damping: the velocity in the bone's frame times the three damping factors, clamped to [0, 1],
       subtracted, and back to world space;
     - store previous and parent positions.
4. Clear the first-frame flag.

## The subtree's size

0x0880EA20 1,107 instructions; 0x0880D370 303 (collision with the character's body: C+24 capsules, each
two bone ids, C+48 their centres; through 0x0880BF5C 125, 0x0880CEB4, 0x08868C14, 0x089A3C18);
0x0880C5A4 165; 0x0880C838 159; 0x0880CAB4 146 (aim: the angle between rest and current direction,
Rodrigues' matrix, two matrix products); 0x0880C430 93 (stiffness); 0x08868128 79; 0x0880C31C 69;
0x088684FC 33; the model's bone functions; about 30 VFPU helpers of 5-40 instructions (0x089A3854-
0x089A4DE4: vector copy/add/sub/mul/scale/clamp, dot, cross, normalize, 3x3 and 4x4 transforms, 4x4
product, rigid inverse, sin, cos, acos, atan2, quaternion to and from matrix). About 3,000 instructions.

## The callees (inclusive cost on the map, from [hot]'s self time)

0x0880EA20 itself 3.4-4.2%, 0x0880CAB4 1.5-2.8%, 0x0880C838 0.7-2.2%, 0x0880D370 0.4-1.5%,
0x0880BF5C (from 0x0880D370) 0.3-1.2%, 0x0880C5A4 0.4-1.0%, 0x0880C31C 0.3-0.5%, and part of
0x08867FEC's 4-6% (the angle between two vectors; also called by the object pass).

## The rewrite

Plain C++ for the whole subtree, the VFPU work in local floats (the library's exact operations: same
operand order, same rounding, the same transcendental functions), stack scratch not written (below the
caller's sp, dead at the return). Checked with difftest --state (vita/natives/d012_capture.hpp; test
285's captures) in --abi mode: every call, every ABI register, every RAM byte above the stack.

## Test 286: the first piece, measured before the rest (0x0880CAB4)

Host, both captures, difftest --state --abi: identical (calls, ABI registers, RAM above the stack); a planted
fault (one matrix word 1 ulp off) is caught at once. Instructions on the host (callgrind, 10 runs of capture
1, units 0002 and 0024 at -O3 on both sides):

| | generated | rewrite |
|---|---|---|
| 0x0880CAB4 with its share of 0x08867FEC | ~412k | 250k (-40%) |
| the whole of 0x0880EA20's subtree | 2,765k | 2,596k (-6%) |

Where the rest goes (generated, same runs): 0x0880EA20 itself 626k (23%), 0x08867FEC 388k, 0x0880BF5C
370k (the capsule test, 40 calls a run), 0x0880D370 347k, 0x0880CAB4 327k, 0x0880C838 227k,
0x0886808C 89k, 0x0880C5A4 79k, vminmax 74k, 0x0880C31C 64k.

Projection, if the other pieces gain as 0x0880CAB4 did: about 40% of the subtree's 13% of the game thread,
about 2 ms a frame on the map.

## Second and third pieces: 0x0880D370 (with 0x0880BF5C) and 0x0880C838 (with 0x0886808C, 0x0880C150)

- 0x0880D370, the node against the character's capsules: rewritten for the case where no capsule reaches the
  node (every capsule in both captures); where one does, nothing has been written yet and the generated code
  runs the whole call.
- 0x0880C838, the two angle limits: rewritten whole, the clamping (0x0880C150) and its wrap-around (fmodf,
  0x089941C0, as std::fmod, exact) included; where fmodf would see a value that is not finite, the generated
  code runs the whole call.
- Checked: both captures, plus six variants of them with every node's limits narrowed, swapped across the
  +-pi seam, or drawn at random (the clamping and the fmodf path run in these; vita/natives/tests has no copy:
  the variants are made from the captures, which stay local): identical in --abi mode.
- Instructions on the host (callgrind, 10 runs, -O1 on both sides), the whole subtree:

| | generated | rewrite (0x0880CAB4, 0x0880D370, 0x0880C838) |
|---|---|---|
| capture 1 (8 nodes) | 3,918k | 3,029k (-23%) |
| capture 2 (14 nodes) | 6,320k | 5,048k (-20%) |

Left in the generated code: 0x0880EA20's own loop, 0x0880C31C, 0x0880C5A4, 0x0880C430, the two
gravity helpers. The rewritten pieces now spend most of their time in 0x08867FEC (the angle; about a
fifth of the rest) and in copying the VFPU file in and out at each native's entry and return; one native
for the whole subtree removes the copies.

## Test 286: the whole subtree by hand

swing::update() in d012_native_swing.hpp runs 0x0880EA20's frame loop for initialized nodes with every callee
by hand (no runtime calls). swing::covered() decides at entry (step above 0, not the first frame,
every node initialized, nothing to rebuild, no stiffness, no drift helper, every bone present); the rest runs
the generated code. A piece it doesn't cover mid-call (a capsule reaching a node; fmodf on a value that is
not finite) puts back what the call wrote (swing::Undo: the nodes, C+48's vectors, C+60/61, each bone's
world matrix before it is written) and hands the call to the generated code.

Host instructions, one call, the subtree's units at -O3 (callgrind, 10 runs):

| | generated | by hand |
|---|---|---|
| capture 1 (8 nodes) | 2,911k | 1,038k (-64%) |
| capture 2 (14 nodes) | 4,666k | 1,711k (-63%) |

Identical on both captures and 14 variants in --abi mode: limits narrowed, across +-pi, at random; wind
above 0 with slots whose time has run out (the rand draws), running, and of length 0, two seeds. Planted
faults caught: one velocity 1 ulp off; rand's increment off by one. The gust slots and the rand word are in
swing::Undo's list.

Not covered yet: the paused frame, the first frame, nodes not yet
initialized (the settling pass), local rotations to rebuild (0x089A4C80, 0x089A4180, 0x089A4DE4), stiffness
(0x0880C430), the drift helpers (0x08868128, 0x088684FC), and 0x0880D370's contact path. The [swing] line
says which matter in play.

## Test 286's result

- **Test 286's result** (log b9ad55a4; world map, same spot, on 70-156 s, off 180-201 s, on 218-305 s): kept.
  - 0x0880EA20 a call: 255k / 414k / 254k cycles, 107k / 231k / 107k instructions; 8.6% / 13.2% / 8.8% of
    the frame. Core 0: 14.91 / 15.49 / 14.45 M cycles a frame; game thread 35.10 / 36.88 / 33.78 ms; fps
    27.9 / 27.0 / 28.8. The rule (1 ms lower in both on windows) met: 1.8 and 3.1 ms. Picture right.
  - Coverage: on the map 4.95 of 5 calls a frame whole by hand, 0.05 handed back (a capsule reaching a node).
    In battle 0.39 whole, 0.74 not covered, 0.56 handed back a frame (0x0880EA20 is 2.5-3.5% of the frame
    there).

## Test 291: contact, settling, and no VFPU register file

- 0x0880D370's contact paths and the settling pass rewritten (see CHANGELOG, test 291).
- D012_VF_TRACE (d012_vfpu_local.hpp) records the lanes a helper reads before writing them. On the 52
  states and 400 random calls of 0x0880CEB4: none (only VCMP's merge of the condition register). So each
  helper gets its own scratch file (D012_VF_SCOPE), kept in registers by the compiler, and update() keeps
  in locals what the generated code staged in its frame. Host instructions a call at -O3: 772k (capture 1)
  and 1,268k (capture 2), against 2,911k and 4,666k generated.

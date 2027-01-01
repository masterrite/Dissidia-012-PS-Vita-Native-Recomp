# The stage collision module: the rewrite (the plan, and where it stands)

## Why this first

Test 270's CPU profiles (Replay 17 x3 at 24-26 fps, Replay 20), ms a frame including callees: the frame
(0x08882530) 31-33; the task dispatcher (0x0888245C) ~16, of it the battle camera manager (0x08B3C41C,
OBJ_CAMERA_MANAGER) 3.2-6.2, of that the ray test 0x0889BEB0 1.9-4.6; the object pass (0x0883C2E8) 9-10.7.
By module, time on its own: stage collision (0x08897000-0x0889FFFF) 0.5-7.0 (the most in the worst stretch),
the model module (0x089B0000-0x089BFFFF) 3.7-4.3, the graphics library about 1.1. The heavy stretches need
4-8 ms off the game thread (35.7 ms against 33.3).

## What is known

- **0x0889BEB0** (2,136 bytes): the ray test. 23 call sites, mostly the battle overlay: the camera's collision
  step 0x08B3DE68 (port-src/docs/research/battle-camera.md, modes 0 and 1), the ground probe
  (moveset-format.md, opcode 0x70), 0x08A86A8C. Calls 0x0889DC30 for each face it tries, 0x088735E4 (FPU,
  460 bytes), 0x088972C4, 0x0889740C, 0x0889D934 and the vector helpers 0x089A34F4, 0x089A3528, 0x089A3590,
  0x089A3680, 0x089A36B0, 0x089A36E4 (the maths library inside the graphics library's range). One jalr.
- **0x0889DC30** (396 bytes): ray against one face (a triangle, or a quad as two). a0 the face (vertex numbers
  as u16 at +8..+15, 0xFFFF: no fourth), a1 the vertex table (16 bytes a vertex), a2 non-zero: back faces too;
  the ray in the VFPU (C410 start, C420 direction); epsilon 1e-5; returns the distance in f0, FLT_MAX on a
  miss. Already hand-written (vita/natives/d012_hot_natives.hpp, native_0889DC30, test 203: exact, no measured
  gain), still called once per face through the runtime with the ray in the context.
- **0x0889C708** (2,044 bytes), reached through 0x088978C4 / 0x08897924: a second query; calls 0x0889DDBC
  (820 bytes, a per-face test like 0x0889DC30, VFPU) and 0x0889D954.
- **0x0889CF04** (1,820 bytes): movement against the stage; calls 0x0889BEB0 and 0x088978C4. Called from
  the battle overlay, 0x0883B470, 0x08851480.
- The GNU disassembler leaves VFPU instructions as .word: read the VFPU parts from the generated code
  (each operation a named helper with its registers).
- The camera manager updates every camera slot that holds a camera: two in a battle, one per fighter. The one
  not shown is not waste: each player's stick input is turned into movement relative to that player's camera.

## The plan

1. Read 0x0889BEB0 (the walk over the stage's collision data and how it picks faces) and write it with
   0x0889DC30 inlined: the ray in locals, vertices through plain pointers, no runtime calls between them.
2. The same for 0x0889C708 with 0x0889DDBC, then 0x0889CF04 above them.
3. Check: a PC harness against the generated code, bit for bit (memory, results, the registers callers can
   see), on random faces and rays and on recorded real queries; x86 and ARM. Then a Vita build, measured in
   paired windows with a rule fixed beforehand.

## Status

- 2026-12-11: module mapped (this file).
- Test 272: **0x0889BEB0 written by hand** (`d012_native_collision.hpp`, `native_0889BEB0`), with everything it
  calls in it: 0x0889740C, 0x0889D934, the box test 0x088735E4, the face test 0x0889DC30 (the arithmetic of
  test 203's native, as a plain function), the hit record 0x088972C4 and the six vector helpers. The ray, the
  grid range, the box and each face test are locals; guest memory is read through the generated code's own
  addressing; no runtime call, no VFPU round trip, no stack frame in guest memory. A query with a callback (t2)
  is declined and keeps the generated code (that path calls game code for every hit).
  What it leaves: v0, the hit record, C410/C420 (the ray, as 0x0889D934 leaves it), callee-saved registers
  untouched. Caller-saved registers, f0-f19, the rest of the VFPU and the stack below the caller's sp are
  scratch (as `difftest --abi` defines it).
- Checked against the generated code (`tests/collision_test.cpp`, `tests/collision_test.sh`): the generated
  0x0889BEB0 and its callees run with a small runtime of the test's own; random stages (grids of 0-4 cells an
  axis, boxes around the cells or not, face lists with negative counts and face numbers, triangles and quads,
  materials, face masks, back faces), rays from inside and outside, axis-parallel, zero, NaN and infinite
  components, limits at and below zero, FLT_MAX and NaN, the stage's no-query states, grids 0-2 and bad ones,
  with and without a record. Compared: v0, pc, sp, s0-s8, f20-f31, C410/C420, and the memory window.
  - x86 -O1, seeds 1-3: 60,000 compared, 0 differ (6,000+ hits, 4,800 records written; 1,800 callback
    queries declined with nothing written).
  - Planted faults, all caught: 1 box test `<=` for `<` (19 of 20,000 differ), 2 the last z cell skipped
    (1,350), 3 the record's list number off by one (1,622), 4 the back-face flag not masked to its byte (3).
  - x86 -O3, seeds 7-9: 90,000 compared, 0 differ (10,500 hits, 7,400 records written).
  - ARM (cortex-a9, -O3, qemu), seeds 11-12: 18,000 compared, 0 differ.
  - VitaSDK -O3: the native is 5.4 KB of code with its helpers inlined; no warnings.
- Test 272 also: **0x0889C708** (the sphere test) with **0x0889DDBC** (sphere against one face) and the cell
  test in it, and **0x0889CF04** (the movement: steps no longer than the radius, up to five contacts a step,
  pushed out along the contact normal or placed on the line where two contact planes meet, then a ray from
  the old center to the new one that sends the sphere back on a hit), which calls the other two natives as
  plain functions (the queries' bodies are `ray_query` and `sphere_query`; the three natives are thin entries).
  All three decline a query with a callback. 0x0889CF04 keeps its hit record in the game's frame, as the
  game does, so a stale record (no query wrote it) reaches the caller the same way; 0x0889C708 likewise keeps
  the face test's point where the game's frame has it.
  - The harness has three query kinds now (ray, sphere, movement); spheres of every size (0, negative, NaN,
    infinite, FLT_MAX), face normals true to the faces (some flipped) or random, random bytes under the
    caller's stack, movements of zero to 40 radii, toward vertices, NaN, the new center's place the sphere's
    own. C400 is compared too.
  - x86 -O1: ray and sphere 20,000, movement 6,000 (1,865 with contacts): 0 differ.
  - x86 -O3, seeds 7-9: 30,000 of each kind, 0 differ (9,242 movements with contacts).
  - Planted faults 5-14 all caught: the quad skipping the third edge (165 of 20,000), the quad's other half
    in the wrong order (188), the sphere not shrinking (295), the quad's inside test `>=` (6), the foot on
    the plane not negated (581), the line point's sign (482 of 6,000), four tries for five (51), the normal not
    flipped (272), no return on the final ray's hit (377), the record's +10 not copied (3,585).
  - ARM (cortex-a9, -O3, qemu), seeds 11-12: 4,500 of each kind, 0 differ.
  - VitaSDK -O3: no warnings; the natives are 5.4 KB, 4.7 KB and 10.5 KB of code.
- Harness fix (same test 272): cases now start with the VFPU prefixes at their defaults, as the game has them
  between functions. Before, a fresh state had them cleared, the natives declined, and the first case of
  each run compared the generated code with itself (later cases started from the state a run left, with
  default prefixes, which is why the planted faults were caught). Two NaNs now count as the same value:
  which operand's NaN an operation passes on is the compiler's choice in C++ (it may swap an addition's
  operands), so the generated code's own NaN signs change with the build (seen once in 10,000 movements,
  with a radius of FLT_MAX). Every other bit is compared. Rerun: x86 -O3 seeds 31-32, 20,000 of each kind,
  0 differ; ARM seed 41, 500 of each, 0 differ.
- Speed on the PC (x86 -O3, `collision_test N seed which bench`, the generated code calling its callees
  directly as on the Vita; the same random cases), per call:
  - instructions (callgrind): ray test 6,086 -> 2,102 (2.9x fewer), sphere test 5,247 -> 2,108 (2.5x),
    movement 21,230 -> 7,704 (2.8x);
  - time: ray test 0.55 -> 0.20 us (2.7x), sphere test 0.45 -> 0.22 us (2.1x), movement 2.22 -> 0.85 us (2.6x).
  The Vita's ratio is not known from this: test 272 measures it.
- Not covered: queries with a callback (they keep the generated code), and 0x0889DDBC called from elsewhere
  (it is not replaced on its own).

- Test 298: **0x08896CBC** (the probe: a probe mesh's face under a point) and **0x088976E4** (the ground
  height under a point, then from three points 1 cm around it when there is none) written by hand whole, in
  `d012_native_ground.hpp`: with them 0x0889D96C, 0x0889D980, 0x08935524, 0x0889DAD8 (the probe's face test,
  VFPU), 0x0889740C, 0x08935828, 0x089A34C0, 0x089A34F4, 0x08899D14 (the query over the stage's 2D grid),
  0x089A3528, 0x089A3590, 0x0885BE40, 0x0889877C, 0x08899968 and 0x0889D994 (the face's weights, VFPU) and
  0x088972C4. Found by replaying test 297's states of 0x08A64400 (the battle overlay's per-character update)
  under callgrind: the two take about a third of it, called from 0x08A95CC4.
  - Quirks kept: 0x0889D994 tests the quad's other half from the first triangle's second corner when the
    first triangle failed only on its winding (the registers it reads the point from hold that corner by
    then); 0x08899D14 writes the record's point height from the last face test, not from the face it keeps;
    v0 is what the last callee left (down to an address in a frame a vector helper returns); the probe's
    mode 1 reads its 256-byte table (0x089D6AF8) as the game copies it to its frame, and declines more than
    256 boxes (the game's code would write past its frame).
  - Checked against the generated code (`tests/ground_test.cpp`, `tests/ground_test.sh`): probe meshes in each
    mode (grid, boxes, every face, off) and stages with 2D grids, boxes, face lists, triangles and quads,
    degenerate and back-facing faces, materials and their count, masks, the three grids and bad ones, the
    no-query states; points over faces, on corners and at a corner's exact height, NaN and infinity; with and
    without a record. Compared: v0, pc, sp, s0-s8, f20-f31, f0, C430, S733 and the memory window.
    - x86 -O3, seeds 7-8: 20,000 of each, 0 differ (4,086 probes found a face, 3,217 heights found).
    - With the check built in (D012_GROUND_CHECK=1), x86 -O1 seed 9: 3,000 of each, the check found 0
      different. (A first run found one: a NaN in the record with another payload; the check now counts any
      NaN equal to any other, as this harness does.)
    - Planted faults, caught: the probe's `<= py` as `<` (23 of 3,000), the half's corner quirk dropped (1),
      the height's `<= best` as `<` (64), an offset changed (1,923), the record's height from the kept face
      (99), the second half's weights swapped (320), the boxes' test inverted (371). (The helpers' frame
      address in v0 off by 4 was not caught: no input reaches that v0 at the return.)
    - ARM (cortex-a9, -O3, qemu), seed 11: 1,500 of each, 0 differ.
    - VitaSDK -O3: no warnings; with the check, 3.7 KB and 6.3 KB of code.
  - The six states of 0x08A64400 replay identically with the two natives (difftest, RAM and registers at its
    return); 0x08A64400 runs 285 k host instructions against 355 k (both sides of the harness counted).
  - The on-device check (test 298, every call both ways on the Vita): 52,847 probes and 85,585 heights over
    the world map and Replay 17, 0 different. Taken out in test 299, which measures the rewrite on / off / on
    with its own setting, "Hand-written: ground queries". Harness rerun without the check, x86 -O3 seed 21:
    20,000, 0 differ.
  - Test 299, the world map, its switch on / off / on: game core 14.64 / 14.94 / 14.77 M cycles a frame,
    0x08A64400 247k / 275k / 247k cycles a call: kept on; the switch is gone in test 300.
- Test 310: the sphere and ray queries' face loops request the next faces' data ahead (pld) and test a face's
  mask before reading its material; d012_collision_ahead switches the requests (pmu.cpp flips it every
  report). Harness: x86 -O3 seeds 7-8, 20,000 each, 0 differ.
  Test 310's result: the requests fail their rule (33 of 50 pairs) and are taken out; the mask-first order stays.

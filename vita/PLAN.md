# Plan: 30 fps at 960x544

Written after test 352. Replaces vita/natives/PLAN_CORES.md (its history is in CHANGELOG.md; what was tried,
and how it came out, is in vita/TRIED.md: read that before proposing anything).

## Where the frame goes

Game thread, list reader (the renderer reading the game's GE lists) and drawing (the renderer's GXM calls) run
on three cores at once, and the GPU after them; the slowest sets the frame rate.

- **The world map and Replay 23: the game thread.** Test 350: about 34 ms a frame. Test 351 (with 0x088CBDFC's
  check on): map 32.9 ms, list reader 22.8, drawing 22.6; Replay 23's fight 31.5 / 19.5 / 19.4.
- **Effect-heavy fights (Replay 17, Replay 20's EX finish): the GPU.** Test 323's GPU profile: about 30 ms of
  GPU work a frame in Replay 17, 44-63 ms in EX moments. Most of it is the screen's own scenes: stage and
  characters 16-22 ms, the HUD about 8 ms (the gauges' masks: 1.5-2 million pixels a frame), about 2.5 ms for
  each extra screen scene, 3.3 ms for some 445 tiny draws; off-screen effects only 2.3-4.6 ms.
- **The drawing thread's own time** (test 351, the map): about 16 ms a frame in draws: GXM calls 4.5, uniforms
  3.1, copies 3.4, programs 7-8.

The game's drawing is the PSP's: immediate, in order, render targets switched and read back freely, many tiny
draws. GXM draws a scene at a time in tiles; each scene loads and stores its whole target, and every state
change and draw costs on the CPU. The renderer copies the PSP's order one for one now, so it pays that again
and again. Most of what is left is there.

## Test 352's baseline (log 08688d17)

- **CPU profile, the world map** (30 s, 28.0 fps, 35.7 ms a frame; game code 33.8 ms). Most time on its own:
  swing bones 3.37 ms (hand-written), animation channels 2.85 (hand-written), the model drawer 1.87
  (hand-written), bone matrices 1.15 (generated), the graphics library 3.43 in all (0x089A12FC 0.89; called
  mostly from 0x08876634, 1.15). By module: model 6.46 ms, graphics library 3.43, stage collision 2.12. The
  drawer and the library together are about 5.3 ms a frame, but most of the library's time is not the drawer's
  (by caller: 0x08876634 1.15 ms, 0x08839D84 0.36, ...); the drawer's subtree, the library's part in it
  included, is 1.87 ms.
- **GPU profile, probe frames** (one every 2 s): Replay 20 median 30.4 and 32.5 ms (up to 67 in its EX
  finish), Replay 17 31.2 (up to 58), Replay 23 28.6 (up to 48). The screen's scenes are 85-88% of it (25-28 ms,
  7.4-8.6 million pixels, 560-640 draws, about 3.4 ns a pixel); off-screen buffers 2.2-3.4 ms; the copy about
  1 ms. GPU time follows pixels.
- Every frame's biggest pixel costs: full-screen untextured opaque quads, the game's clears drawn as strips,
  about 2.1 million pixels on the screen (three) and 0.56 on the 1024x544 buffer; the HUD's gauge masks (CLUT8
  128x128, alpha-tested, writing depth) 0.8-1.3 million, footprint_opaque's target; a full-screen reverse
  subtract with a 512x512 texture (four draws, 0.5 million); the effect sprites (128x128, blended,
  alpha-tested) the rest.

## Phases

Every step: its check on when it first ships; measured on/off/on over the same stretch with the rule written
down before the test; obsolete code removed rather than switched off. The renderer is mine to change (the user,
test 349 and again after test 352).

**Phase 0, baseline (the user, test 352).** Done: above.

**Phase 1, ready GPU levers (test 353).**
- footprint_opaque: a 2D draw is drawn opaque when the texels it samples are all opaque (until now only whole
  opaque textures were). Aimed at the HUD's gauge masks. Written in test 323 and held back (work/held: to be
  brought onto the current renderer; host test footprint_test.sh, four planted faults caught).
- Frame analysis, the picture unchanged: each frame's draws recorded as they are handed over, and a log line
  of what a whole-frame renderer could save: screen scenes against the ones needed, off-screen buffers never
  read, draws that could join (same state, next to each other in what may be reordered), state changes.
  Read against phase 0's profile, it says how much of the GPU and drawing time is scene and draw overhead and
  how much is pixels.
- Done in tests 353-355: "Opaque by texels" (kept); the EX Burst background (its real cause and fix: test 386); the clears measured: 3 a frame in fights, all
  whole-screen, 1 colour and depth, 2 depth only, 1-2 starting their scene, 1.57 million pixels.
- Test 356: a depth-only clear that starts a screen scene becomes GXM's background depth: out (it almost never
  applies; the fights' depth clears come in the middle of their scene). The clears stay as they are.
- The EX Burst's effect (test 354): about 2 seconds at 17-19 fps each time, GPU-bound; screen scene 4 draws
  390-460 blended textured draws, 12.7 million pixels. A phase 1b candidate.
- Then, measured each: tiny draws and flat layers merged.

**Phase 1b, effects suited to GXM (same look).** Only code whose results feed back into game state (animation,
collision, AI) has to match bit for bit; anything that only reaches the screen is judged by the picture, so it
may use fewer passes, NEON and different maths. Before treating a game function as screen-only: check that
nothing the game reads later comes from it.
- Hooked by the game function that draws each effect: a native on it writes a port marker ("effect N, these
  parameters", the 0xA6 NOP), and the renderer runs its GXM version; switched off, the original path runs (the
  on/off/on measurement).
- What changes: several passes over the same mesh (the EX backdrop: three full-screen meshes over a depth pass)
  into one pass sampling every texture; stacked flat full-screen layers combined into one blend; additive
  particles batched (adding with clamping gives the same result in any order; not across alpha-blended draws
  between them, nor when they test depth they write); blur chains as one pass of several samples at the
  buffer's PSP size. Where the PSP stores 8 bits between passes, the shader rounds the same way between stages.
- The look checked on the Vita: the original path and the replacement drawn into off-screen buffers from the
  same frame and compared (within 2 of 255, as for EX Revenge), then looked at on the device.
- Which effects first: phase 0's profile and phase 1's frame analysis.
- Where they are drawn: vita/EFFECTS.md. One engine; two leaves (0x08942FB8 sprites, 0x08972194 small models) draw nearly all of
  it, so those two are hooked instead of each effect.
  The effects outside it, EX Revenge and the gateways' swirl included, stay as they are (the user).
- The whole disc (377 effect files, 32 characters): 89% of effect elements are types 10, 11, 20 and 21; those and the other
  sprite types all end in the two leaves.

- (The list reader's loop, test 360: kept, the map 28.4 -> 24.55 ms.)
- **The EX Burst, from test 356's profiles** (93bcda85, Replay 20 at its heaviest, 57.7-59.7 ms): screen scene 4 takes
  36-37 ms: 434-447 blended draws, 17 million pixels (33 times the screen), nearly all 3D glow quads, no single one over
  5%. The first half-size layers were out (tests 260-269: no gain, wrong picture). Candidate: cut the 3D quads to the part of
  their texture that adds something, as trim_quad does for 2D ones: the same picture, fewer pixels. Test 361:
  out, it cut nothing in the finish. **Test 362** (the user: half-size glow again, layers merged): the whole of such a
  scene, added and alpha-blended draws alike, in one 480x272 layer against the screen's own depth, laid down once by the
  next screen scene, only in heavy moments. Hoped for (not measured): scene 4 from 36 ms to 10-15. If it
  holds: next, the sky (10 ms). 362: 2.8-4.1 ms of the 5 its rule wanted, and characters lost their place in front (fixed in **test
  363**: 34.0-34.2 ms against 41.5, **kept**). The sky's three layers are three domes, not one mesh: no merging; its alpha test
  without discard was no faster (363, out). If the finish must be faster still: phase 4, the user's call.
- **Effects outside the EX Burst** (the user, after test 363): there the game thread is the limit (34-41 ms), and what grows is the effect
  engine's own code, mostly updating particles. **Test 364**: the generated vector code on whole NEON registers, kept (Replay 17 30.7 ->
  28.7 ms, Replay 23 31.7 -> 30.3).
- **Terra's Holy** (the user, after test 364): the game thread first, then the GPU, when her five orbs
  are very close to the camera and their glow fills the screen (the user). Test 365: the music's
  reads no longer stop the game (kept); more of the orbs' glow in the glow layer (missed, out). Up close they are still at 23-27 fps. The rest
  of its frame is about 25 ms without any glow (the sky 10, the HUD 6): that is phase 2's. What is left of the game thread's dips is spread
  over hundreds of functions: the effect engine's tree by hand (updating: 0x0894B48C, 0x0894BA60 and the element types' updates; drawing:
  0x08949E2C down to the two leaves), about 3 ms of 40 there, or phase 5 (PGO), which is for spread-out time.
- **2x multisampling** (the user, after test 365): in battles alone it held 30 outside heavy glow and fell to 18 fps in it (test 366). Test
  367: maps, battles and menus, off by itself while the GPU is behind. Kept.

**Phase 1c, model packets (the user: 1c, then 1b).** The hand-written model drawer (0x089B46F8,
d012_native_draw*.hpp) walks a model's parts, groups, meshes and primitives on the game thread and writes the GE
words for each. For the map, which the game thread holds: the drawer's whole subtree is 1.87 ms of its 33.8 ms
(phase 0; not 5.3 ms, which counted the graphics library's other callers). On the PC (callgrind, real models
from a captured battle): the walk and the state words about 75-80% of a big model's instructions, the bone
matrices about 17%. Aim: about 1.5 ms off the map's game thread; the walk moves to the list reader.
- **The packet**: the game thread writes, in place of the parts' words, a NOP tagged 0xA8 and a block: the
  drawer's arguments (model, flags, chosen parts, count, stride), the list position the words would have
  started at, and a copy of everything the walk reads that the game changes from frame to frame: the model's
  own block (+0..+208: flags, masks, colour, scales, uv offsets, the world matrix), the bone matrices it points
  to (+12), each drawn part's record (256 bytes) and morph weights, kEnvironment and its matrix. Models,
  meshes, materials, primitives and texture records are the model file's and are read live, as the vertices are
  now. The library's matrix flush, the closing words, v0/v1 and the list pointer stay on the game thread.
  Models with the draw hook set (game code per primitive) keep the current path.
- **The reader** runs the same walk (one source, templated on where it reads and writes) on the packet: reads
  of the copied blocks come from the packet, the rest from guest memory; the words go to a buffer of its own
  at an address outside the game's memory, which the reader follows like a list (the bones' sub-lists are
  CALLed inside it), then carries on after the packet.
- **Step 1, the check build** (test 357; host test: 1,960 packets the same): the game thread writes the packet and then the words as now; the reader
  expands the packet and compares its words with the game's, word for word (the words' own list addresses
  moved by the difference of the two starts), then reads the game's words as now. A "[packets]" line: models,
  words compared, different (the first few logged with the model, part, primitive and word). Nothing drawn
  changes. Host test first: packets from captured battle states (draw_states.py's models) expanded and
  compared with the native's words.
- **Result of step 1** (test 357's log): 397,311 models, 0 different. The expansion was too slow (the reader +11 ms
  on the map); brought from about 5 times the walk to 2.2 times (PC). Writing a packet costs about a quarter of
  the walk, so the game thread's saving on the map is estimated at 1.2-1.4 ms.
- **Step 2** (test 358, kept: the map's game thread 33.0 / 33.9 / 33.0 ms on/off/on, the reader 28.3 / 23.5 / 28.5): the game thread writes only the packet; the reader expands it and reads the result. The check
  stays as a setting. Measured on/off/on on the map (CPU profile: 0x089B46F8's time; [cores] game thread).
  A replay staying the same (the fight's outcome) checks that nothing the game reads back changed (the VFPU
  registers the walk leaves, the list room).

- **Packets with a list reader bypass** (the user's idea; measured on the PC on complete frame lists in the captured map
  and Replay 17 states, video-memory lists not included). The map: 12 models are 26,600 of 50-55 thousand words
  (about half), 31-34% of the reader's steps (a bone run counts as one); Replay 17: 30-36% of the words, 22-27% of
  the steps. On the map about 8,400 of the models' 10,800 steps are bone matrices: 1,406 uploads a frame, each BOFS, BASE,
  CALL, the run, RET. A full bypass isn't needed: **step 3** (test 359, out by its rule: the reader +4.2 / +4.95 ms against 358's +4.9): the expansion writes all of a mesh's bones as one
  block instead of a CALL each. Estimated 2-3 ms off the reader on the map.

**Phase 2, the pipeline rewrite (now; the user, after test 367: before PGO).** What the game's frame costs in passes, from the draw logs: 4-5
screen scenes a fight's frame, of which one break is always needed (the bloom reads the screen into 30x17) and one sometimes (the 256x128 picture).
1.-3. **Done (tests 368-369, kept)**: the screen's draws held back, the outline buffer without a copy, off-screen scenes the size they draw. 1.8-2.4 ms
   less GPU time a frame in Replay 17's last 30 seconds.
4. **What the list allows: done (test 370, kept; 1.4-2.2 ms less)**: the depth loaded and stored only where something looks at it; depth clears that nothing sees left
   out; the 256x128 picture of the screen drawn only when an effect reads it. Not done: batches joined across others (most have matrices of their own;
   it would save the drawing thread's time, which has room) and draws under a later opaque one (the GPU already leaves those out).
5. **The sky and the programs: done (tests 371-373)**: a full screen costs what its fragment program has in instructions (GPU 222 MHz, 16 pipes, one each a
   clock: 3.6 a nanosecond). All 23 common programs rewritten for that: Replay 17's mean GPU time 24.4 -> 21.0 ms. The stage's depth before the
   sky: out.
6. **4x multisampling: done (test 374, kept)**: on through Replay 17 but for about 14 s at its end; 29.90 fps, 1 second under 28 (2x off: 4), the GPU 29.0 ms on average (none
   21.0, 2x 24.2). Replay 23: off twice for about 15 s.
7. **The fighters' shadows (test 375, kept: 2.2 ms less GPU time, and shadows, which were missing)**, softened as on the PSP in test 376 (0.85 ms of GPU time,
   0.5 allowed: too much). Tests 377 and 378, the shadows of the models
   themselves as the user wished: too dear (TRIED.md). Test 379: the game's own shapes, soft, every frame, darker in fights. Test 380, kept: the models again, a dozen parts
   each (Replay 17: the GPU 26.83 ms, the drawing thread 23.9).
8. **The glow of close-ups: done (tests 381-383, kept by the user)**: 4x is off for 27 s of Replays 17, 20 and 23 together (test 380: 85).
9. **The scene of 30x17**: 0.2-0.4 ms since test 369. It is the game's bloom, and it never showed (test 384). The split of the screen's scene around it stays: the shadows' picture (made from the stored
   depth, laid down by the stencil) and the glow layer need the same one. The depth at 4x is what it costs, loading it about 2 ms a frame (61 scenes of test 383's log, fitted against
   their pixels and vertices). A 16-bit depth buffer (GXM's D16) would halve that; it has no stencil, which the shadows need. Not done.
10. **The vertex programs: test 384** (16-bit colours in a few instructions). All of a frame's 33,000 vertices take at most 1.3 ms.
11. **The stage and the fighters solid for the GPU: test 384.**
The seconds under 28 fps of Replays 17 and 23 are now the game thread's (36-39 ms in them).

**Phase 3, exact PSP depth.** (Test 384: ties without it, for see-through layers too. What is left is where the PSP itself has stripes, and solid layers in one plane.) A fragment program can write depth on the Vita: test 246 ("PSP depth") did it for
every draw and fixed the floor, but rounded (the EX Burst background stood still) and cost the GPU its
hidden-surface removal on every draw (14-18 fps in fights). This time: truncating, and only where a tie can
happen; the nudge (kNudgeStep, kNudgeMost) removed once it is in.
Then: the GE's z (after the viewport, 0-65535) to the fragment program, linear in screen space (z*w and w
passed, divided); clamp to 0-65535 when 0x1C is set, discard outside min/max Z, truncate (the PSP truncates;
test 246 rounded and was wrong); GXM's clip z kept inside its range; DF32 depth surfaces, one per GE depth
address (0x9E, ignored now; about 2 MB each at full size). Exit: the draw-count nudge gone, Order of
Sanctuary's rocks and Replay 20 right, the GPU cost known per draw class (a draw writing depth in its program
loses hidden-surface removal; nearly every battle draw is blended or alpha-tested and has lost it already).
Interim if needed: a fixed bias for draws that don't write depth. Also here: off-screen buffers read at an
offset, and textures re-hashed only one frame in 32 (stale pictures; fits Replay 20's first-play freeze).
PPSSPP is GPL: its behaviour may be learned from, no code taken.

**Phase 3b, textures in GXM's form (last, maybe never).** A side cache keyed by content hash, built from the
user's own files on their own machine and never shipped (like the generated code): every texture decoded
once into GXM's formats (CLUT4/CLUT8 kept with their palettes), uploaded without decoding at run time. The
renderer already caches decoded textures by hash, so this mainly cuts first-sight hitches; it still hashes
guest memory to find them. Textures the game changes in memory stay on the current path.

**Phase 4, EX moments.** If still over 33 ms: accept the dips, lower the resolution in those moments only, or
give the EX backdrop its own path. The user's call.

**PSP maths (the user, after test 382: before PGO; after save states).** In since test 388, automatic since test 389 (CHANGELOG.md has both). A replay plays right only with the maths it was recorded with. Its save says who recorded it:
PARAM.SFO's hash per console (SAVEDATA_PARAMS +0x20) is 16 bytes of 0x01 in the port's saves (savedata_crypto.cpp), a real one in a PSP's. PSP maths is on for a PSP's replay only (d012_replay_maths.cpp); no switch.
Cost (log f11f1e20): Replay 17 28.4 ms of game thread a frame without, 35.4 with (29.86 and 27.70 fps); Replay 01 with 27.6 ms, 29.92 fps, right to its end. Open: log2's last bits from 4 up, the random numbers (effects only).
PGO's recording needs a PSP's replay too.

**Phase 5, PGO for the game thread: last** (the user: a profile only fits the code it was recorded on, so after every rewrite). GCC -fprofile-generate / -fprofile-use. Instruction-cache stalls are
14-15% of core 0's cycles. Needs a menu item that writes the profile (Vita apps don't exit cleanly), and a
profile fits only the regeneration it was recorded on. Tried on the map and Replay 23.

## Other open work

- **Release clean-up**: in since test 390 (CHANGELOG.md). Left: the repository's address in the log's build line (vita_build.hpp, kRepository, empty until there is one); the [perf] line and frame_stats' unused parts go after PGO.
- **Save states**: in since test 387 (CHANGELOG.md).
- **Multiplayer over the internet** (the user, after test 326): Dissidia 012's ad hoc modes against other
  players through a community PSP ad hoc server (socom.cc is listed by ppsspp.org/adhoc.html, checked
  2026-12-22). PortableKit/host/adhoc has a client for the PRO ad hoc server protocol (matchmaking on TCP
  27312, the relay on 27313) and hle_adhoc.cpp uses it when the adhoc switch is on and a server is set. Open,
  in order: does it build and run on the Vita; does its relay speak the protocol PPSSPP and socom.cc use; a
  lobby test with a Vita and a PPSSPP player, then a match; whether the relay's delay is playable.
- **Comment pass, the rest** (the user, after test 326): test 327 did the renderer and about fifteen files.
  Every other file: shortest wording that stays exact, no history. Checked with comments stripped (same code);
  goes into whatever build comes next.

## PSP maths: Replay 01 (30 December)

Terra against Golbez, recorded on a PSP in 2019; the user: it goes wrong in the first chase in the port. A replay
keeps the fighters' buttons only (0x088CA680 records, 0x088CA9A8 plays; the CPU's are none: it is worked out again), so
any difference in the maths can part it from the recording.

- Settled with save states of the replay from Adrenaline and from test 387 (both hold the PSP's 64 MB; Adrenaline's is
  LZ4 in two blocks of 32 MB from 0x2A500). THE PORT'S MATHS IS THE CAUSE. At replay frame 627 the length of Golbez's
  knock-back is worked out as |v| / speed (battle 0x08A61660; kept at 0x0979DCB4) and compared with a clock that goes up by 2
  (0x08A612F8): the PSP gets just under 30 and he flies 15 frames; the port's maths gets 30.000002 and he flies 16. The chase
  starts one frame later and 1.28 higher, he reaches the ceiling earlier, and the fight is another one from there.
- Checked: the port's own state at 413 taken on to 567, the PSP's numbers put in there, then played on: with PSP maths the
  length is 29.99998, the +119 slam comes and the numbers are the PSP's up to frame 1400 at least; with the port's maths it goes
  wrong as on the Vita. It parts later (seen at 1600): that start was not the PSP's to the last bit (camera).
- Golbez at replay frame 155, played from the start: with PSP maths every number he has is the PSP's to the last bit; with the
  port's maths about 450 differ slightly.
- Withdrawn: the note that the PSP's ceiling is higher (29.283). It is 28 on both; the fighters were lower.
- PROVEN with the user's own files (his mod, costume 11, among 244 .edat): Replay 01 played on the PC from its first frame.
  With PSP maths and both fixes Terra's whole record (0x09781990, 0x5EB0 bytes) is the PSP's to the last bit at frame 567, the
  numbers on screen are the video's where compared, 840 to 8760, but for two still counting (6000, 8000) (EX Burst at 7200, last hit 1131), and she WINS. With the
  port's maths she is dead at 5870. How: a Vita state in the replay, START, "Play from beginning" (pcrun2/qm.sh; confirm is O).
- In the port since test 388 (CHANGELOG.md), with a switch. Open: what it costs on the Vita.
- The frame time in a fight is fixed (2), so slow frames do not matter.
- The recorder's own test functions, run in the interpreter against the user's PSP recording, found two operations the
  port has wrong whatever the maths setting: round.w.s (an exact half goes to the even number; the port rounded it up)
  and vh2f (a half float with exponent 0 is 0; the port kept it). Both run millions of times a fight. Right since test 388.

# Tried: read before proposing anything

One line each: what, the test, how it came out. Details in CHANGELOG.md.

## Game thread (core 0)

- Kept, hand-written (vita/natives): collision and its triangle test, the ground queries, swing bones
  (0x0880EA20, test 295), animation channels (0x089B1994), the model drawer's subtree (0x089B46F8, test 347),
  the state setter, the lookup (0x088BF4CC), the points (0x08831994), the slot search (0x088CBDFC, tests 351-352)
  and the rest in apply_hot_natives.py.
- Bone matrices 0x089B2974 by hand: no faster (test 279; again after test 350, 6.8 vs 8.2 us on the PC).
- The battle overlay's functions by hand (after test 351): 14 of them, all exact, 1.8-3.5% MORE instructions;
  they kept the guest registers in the context. Only 0x088CBDFC (locals, callees folded in) kept.
- Function-by-function rewrites in general: closed (the user). Gains come only where a function has heavy work
  of its own or calls that can be folded in.
- Swing bones on core 3: tests 305-307, out. Moving work to another core: don't, without a new reason.
- -Os instead of -O3: test 200, -O3 clearly faster. Always -O3.
- Most used code placed together for the instruction cache: test 322, out by its rule.
- VFPU registers in locals: out.
- VFPU operations on whole NEON registers instead of lane by lane, prefix checks gone where none can be set, for all
  generated code: test 364, kept (Replay 17's game thread 30.7 -> 28.7 ms, Replay 23's 31.7 -> 30.3).
- Which stage parts are in view (0x08894B64) by hand (test 365): 0.24 -> 0.19 ms a frame, at most 0.15 wanted. Out with the
  next regeneration.
- Small asynchronous disc reads (the music's) beside the game instead of in place: test 365, kept (the hitches
  of 10-55 ms are gone).
- Generator: the address mask dropped where the base is provably in RAM (after test 350): fewer bics, more
  instructions in all; the mirrors (0x48xxxxxx) rule out the rest. Out.
- Generator: register summaries at calls (after test 350): 0.0 to +0.2% with the natives on. Out.
- Collision queries loaded ahead: test 310, out by its rule.
- The game's original code on the Vita's PSP chip (VitaMipsSDK), the renderer staying ours: a separate test app, December
  2026, out by its rule. Rule: the chip's code at most 85% of the translated code's time over ten saved moments, and a frame
  read from shared memory at most 3 ms dearer than from normal memory. Measured: the chip (333 MHz) 79-82% (2.79-2.91 against
  3.53 ms; 52% when all the Vita's caches start empty): met. Reading 152 KB of list and 1125 KB of points: +11.7 ms (2.8 the
  slower memory, 8.9 clearing the cache; clearing costs about 5 us a KB and 3.4 us a call, so one big call would still leave
  about +9): not met. The list reader would become the slowest part. The rest works: the chip starts from our app, 46 MB of
  video memory left, 60 frames written and read at once with no wrong word, a signal there and back 1.9 us by polling, 60 us
  waking a thread. The chip's results differ from ours in the last bits of some floats.

## List reader

- Matrices as float blocks in the main list: test 283, kept.
- Bone matrices in the drawer's sub-lists as packed runs: test 348, kept (23.8 / 26.2 / 25.9 ms on/off/on).
- The library's world matrix uploads as world blocks: test 349, out by its rule.
- The reading loop: repeated values left out, words read by region, not page: test 360, kept (-28% instructions on
  the PC; the map 28.4 -> 24.55 ms).
- handle_command's command table: test 350, kept (5-8% of the reader's instructions on the PC).

## Renderer

- Opaque things drawn opaque (tests 115-117), half precision, held off-screen draws: kept.
- Depth ties for same-plane layers: tests 247-249, kept. PSP depth rounded to the nearest step (test 246):
  wrong (the PSP truncates), out.
- Screen 2D draws held to the end of the frame (test 258), HUD hold only where it drops a depth write (268).
- Effects at half size (tests 174-175), glow at half size (260-269): no gain, out (it took only the added
  glows and split scenes for each layer; tests 362-363 take the whole scene in one layer).
  Kept: the whole scene in one layer (test 363: the EX finish 41.5 -> 34 ms). Its depth as a copy: no faster, out.
  Subtracting sprites end the layer (it can't hold negative colours); weights by the triangles' areas so that the glow after
  one goes in again (test 365): "to drawn" 69.6 and 44.6 ms, at most 40 wanted. Out.
  The sky's alpha test without discard: test 363, no faster, out.
  The EX sky's three layers in one pass: not possible, three separate domes (found on the disc, 363). GPU time is the screen's
  own scenes, not off-screen effects.
- Swizzled textures: test 252, left out. The copy engine: out.
- The screen in fewer passes (its draws held back, test 368), no copy of the outline buffer, off-screen scenes the size they draw (test 369): kept, 1.8-2.4 ms
  less GPU time over every frame. A median of a probe frame every 2 s is too coarse to measure 2 ms: use the "[gpu] per frame" averages, and the
  whole fight.
- Multisampling: 4x in battles (test 113) and 2x (test 366: Replay 17 18 seconds under 28 fps against 5 without, Holy's orbs up close 17.8 fps
  against 23.2) both too slow where there is much glow. 2x everywhere, off by itself while the GPU is behind: test 367, kept. 4x the same way: test 374, kept (after
  the shorter programs).
- 3D glow quads cut to the part of their texture that adds something: test 361,
  out (nothing cut in the EX finish: 42.2 / 41.9 / 42.0 ms on/off/on; round glows keep 86%).
- Opaque by texels (footprint_opaque, written in test 323): test 353, kept (28-30 draws a frame).
- Clears as scene starts (a whole-screen depth-only clear that starts a screen scene becomes GXM's background
  depth): test 356, out (0.0-0.2 a frame: the fights' depth clears come after other draws in their scene).
- EX Burst background standing still: not the depth, and not the 512x512 texture at 0x095CD140 (tests 353-355, 379): that one is
  the breaking screen's copy of the picture. The cause is a bug of the original game after the world map (test 386).
- Model packets (the drawer's walk run by the list reader): step 1, the check, test 357 (0 of 397,311 different); step 2 test 358, kept (game thread -0.9 ms on the map, reader +4.9); a mesh's bones as one block test 359, out (reader still +4.2 / +4.95).
- The stage's depth before the sky, so that covered sky is not shaded: out. Per vertex (test 371) 9 ms, by boxes kept per model (test 372) 2.8 ms a frame on
  the drawing thread, for 2.4 ms of GPU time (372 against 373): Replay 17 had 7 seconds under 28 fps with it, 2-4 without.
- Fragment programs written for their number of instructions: tests 371-372, kept (Replay 17's mean GPU time 24.4 -> 21.0 ms).
- The shadows of the models themselves, two ways that were too dear (a third is test 380). Each fighter drawn a second time from above, one a frame in turns (test 377): 27.25 ms on the GPU of 27.2 allowed, a frame late. A few dozen
  solids a fighter, moved with its bones by the drawing thread (test 378): 27.56 ms, the drawing thread +3 ms in Replay 17 and +12 on the map with 6-7 bodies in view.

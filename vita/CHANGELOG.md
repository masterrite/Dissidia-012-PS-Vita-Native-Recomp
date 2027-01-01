# Vita build changelog

What each graphics test changed. The build logs only its number
(`build: graphics test N`, from `PortableKit/host/platform/vita_build.hpp`); this file
holds the rest. Newest first.

## Test 390 (release clean-up: no developer settings, a loading picture)

Made on test 389. **A regeneration** (every part of the game code is compiled again).

- **The developer features are out** (the user): the CPU profile, the GPU profile, the performance counters and their plugin (d012_pmu.skprx), the draw log and its pictures at the right edge, and the log screen. Touching the
  screen does nothing any more. (The memory snapshot at the bottom left had gone earlier; only the README still had it.) With them went the clocks, counters and switches in the renderer, the list reader, the kernel and the
  file code that were only there for the log, and those in the game code itself: each call from one game function to another no longer notes which function runs or asks twice whether a profile is on (corpus ABI 14).
- **The log** keeps its start-up lines, errors and one [perf] line a second, for judging PGO. One line, at a random place, says which build wrote it, and where its source is once vita_build.hpp's kRepository has an address
  (the user, test 314).
- **A loading picture** in the log screen's place: vita/livearea/pic0.png, the one the Vita shows while a program starts, stays until the game's first picture, with "Loading" at the bottom right ("Compiling shaders (first start
  only)" while that goes on). Another 960x544 PNG in its place changes both.
- **When the game cannot start or stops**, a message over that picture says why: missing files by name, the renderer's error, or the game's. START exits. If the renderer does not start the game does not run without it any more.
- The hand-written functions are always on; their one switch (D012_NATIVES_SWITCH) is in the tests' builds only.
- psp_maths.hpp without its -Wshadow warnings (names only).
- **Checked on the PC**: half_glow_test against test 389's renderer: the same in the eight scenes that finished (two ran out of time). The game code regenerates with all its hand-written functions in place. Not checked: the whole build for the
  Vita, and a replay with the new game code.
- **To look at**: start-up; any fight. Compare [perf] with test 389.

## Test 389 (PSP maths by itself, for a PSP's replays only; one old log)

Made on test 388. **regenerate.sh runs, but the game code is not compiled again** (nothing in its text or headers has changed).

- **No "PSP maths" switch any more** (the user, after test 388's speed). A replay's save says who recorded it: a PSP signs PARAM.SFO with a key of its own, the port writes 16 bytes of 0x01 there. A PSP's replay plays with the PSP's
  maths; the port's replays and everything else run with the port's, at full speed. Off again when the menus come back; a save state made in a PSP's replay keeps it (d012_replay_maths.cpp). The log says which:
  "[maths] ULUS10566Replay01: recorded on a PSP, played with its maths". The resting on the world map is out with the switch.
- **One earlier log is kept, log_old.txt** (the user); log_1.txt to log_3.txt are deleted at the first start.
- **Checked on the PC**: out of a replay to the menus, Replay 01 loaded there and played: recognised, and the numbers on the screen are those of the run checked against the PSP in test 388. A copy with the port's signature: the port's maths.
  A state saved in that replay and loaded in a new run: 28 of 30 pictures the same, the other two (a fade, one effect) off by 4 and 9 of 255; the fight is the same.

**On the Vita** (log 98b7bfc0): both replays recognised (01 a PSP's, 17 this port's). Replay 01 with the PSP's maths: 29.91 fps, lowest second 23.9, 12 of 295 under 29. Replay 17: 29.74 fps, lowest 24.2, 16 of 136 under 29
(388 with the switch off, the same stretch: 29.86, 24.1, 9 of 137; the same game code). The lowest seconds are the game thread's: 39 to 42 ms.

## Test 388 (the PSP's own maths: replays made on a PSP play right; two rounding faults; the white sparks)

Made on test 387. **A regeneration.**

- **"PSP maths"** in the settings, off by default until the release (the user; his test replays were recorded with the port's maths) (PortableKit/include/psprecomp/psp_maths.hpp). A replay holds the buttons only, and a last bit is enough to part it from the recording: in the user's Replay 01 (a PSP's, 2019)
  a length came out as 30.000002 for the PSP's 29.999998, Golbez flew 16 frames for 15, and the fight was another one from the first chase on (vita/PLAN.md has how it was found).
  - The PSP's vector unit rounds sums of products in its own way, and 1/x, 1/sqrt, sqrt, sine, cosine, arc sine, 2^x and log2 in another. Both from the user's recording (vita/psp_maths), the second solved for: 128 pieces of
    c0 + c1 d + c2 d^2 with the hardware's own cuts, 2 KB a function, every one of the 8 or 16 million results exact. Not known: log2's last bits from 4 up (two places in the game).
  - In the generated code, the interpreter and the hand-written functions alike, four sums at once with NEON for matrices. An overlay module has its own copy of the switch, pointed at the program's when its code is registered
    (corpus ABI 13).
  - It rests on the world map, which has no replays and the least time to spare ("[maths]" in the log), and in 0x08894B64 always: what the camera sees of the stage, 5,000 of a fight's 21,500 sums a frame.
  - In a fight the game's own camera update runs again; the port's (for the map's tilt) had taken its place everywhere.
  - **Replays recorded in the port before this test were made with the port's maths: they need the switch off, the PSP's need it on.**
- **Two operations were wrong whatever the maths** (the recorder's tests): round.w.s takes an exact half to the even number (was: up), and vh2f makes 0 of a half float with exponent 0 (was: its tiny value).
- **The white sparks around the fighters** are drawn: GE lines, left out until now, as quads one PSP pixel wide (draw_prep.cpp).
- **The shadow under Golbez that the PSP's picture seemed not to have** (replay frame 413) is there on the PSP too, smaller and paler; the port's has the model's own outline, cape and all, and is darker, as asked for (tests 377-380).
- **Checked on the PC**: the maths against the PSP's recording (every operation, 0 wrong but log2) and 30 million random sums with NEON under qemu, 0 wrong; the hand-written functions against the generated code with the
  switch on and off (collision, ground, points, triangles, animation, angle), 0 different; Replay 01 from its first frame with the recompiled code: at frame 567 Terra's record is the PSP's to the last bit, and it goes as
  in the user's video to the end: Terra wins. The same with that code compiled for ARM, under qemu. half_glow_test.
- **To look at**: Replay 01 to its end with the switch on; a replay made in the port with it off; a heavy fight with the switch on and off (the log has the speed); the sparks.
- **Result (log f11f1e20)**: Replay 01, with the switch on, ran its whole 293 s on the Vita, as on the PSP, at 29.92 fps. The switch is expensive: Replay 17 27.70 fps with it, 29.86 without (game thread 35.4 and 28.4 ms a frame).

## Test 387 (save states)

Made on test 386. Not a regeneration.

- **Save states** (the user, after test 367): "Save states" at the top of the settings menu, four slots, each with a picture and the time; load, save over, delete. Kept in ux0:data/D012/states (about 5 to 13 MB each).
  They load in the same run and after the game was closed.
  - host/state/save_state.cpp: the file (packed, with a CRC; written beside the old one and renamed, and read whole and checked before the game is touched) and the moment: between two frames, at the game's
    sceDisplaySetFrameBuf, with the renderer, the disc reader and the sound's threads idle. Each module that keeps something for the game adds its part: the kernel's threads, semaphores, events and memory blocks; open
    files; the GE and its lists; sound channels, voices and music (the decoder is opened again and brought to its place as after a seek); the extra heap memory; the costumes chosen; LIBSUPPREACC.
  - Not possible, and said so after three seconds: during a film, with a dialog open or the game saving, online, while a file is open for writing (or decrypted by the PSP's PGD key, which this game never does: its DLC files are plain here, and one held open is opened again at its place).
  - A state fits every build whose parts have the same layout; another build's says "From another version". It also belongs to the disc image it was made with.
  - The date stays today's after loading a state of another day. The play time goes on from the state's.
- **Checked on the PC with the game itself** (the interpreter, no window, scripted buttons): save in the tutorial fight, 300 frames later load, then every frame's memory against a run that never loaded: 0 of 1,301 frames
  different; the same state in a program started anew: 0 of 998. 53 loads in a row between a fight, a story scene and a menu: 0 of 2,160 frames different from each state's first load. From a state loaded in a program started
  anew the game went on through two more fights, the scenes, saving and the main menu. Damaged, cut short and other versions' files are refused with the game going on. Not checked there: the menu page, the renderer's threads
  and the times on the Vita.
- **To look at**: save and load in a fight, on the map and in a menu; load after closing the game. How long "Saving..." and "Loading..." take is in the log ([state]).
- **Result (the user: works; log 136dd8dc)**: a state saved in a fight in 5.0 s (16,100 KiB), loaded from the menus in the same run in 2.8 s and after a restart in 2.8 s (2.0 of it reading the card). After the restart
  that fight went on to its end and into the menus, and the game saved as usual.
- **"Weaker bloom" is now "Weaker", an option of "Bloom"** (the user): indented under it, like "Invert control" under "Overworld vertical camera". The setting on the card is the same one.

## Test 386 (the EX Burst: its background after the world map, and the stage's picture on the breaking screen)

Made on test 385. Not a regeneration.

- **The EX Burst's background stood still in the first fight or replay after the world map: a bug of the original game** (the user: the same in the PSP bubble), put right here.
  Every moving texture is on one list (*0x09AF71F0), moved on by 0x08883F9C unless the first byte of the game's main object (*0x089D69E0) is set. The pause menus of the map (0x08913B58),
  the fights (0x08889944) and the story scenes (0x088E9704) set it; resuming clears it, and so does the end of a fight (0x0888B70C). Leaving the map from its menu leaves it set, and no fight clears it at
  its start. Memory snapshots taken on the map (clear) and in the menus after it (set, ten in a row) show it. The port clears it when the battle overlay comes in (d012_camera.cpp). The stages' own moving
  textures stood still with it.
- **The breaking screen at the start of an EX Burst** (GLASS_CRACK, 0x08ACE908; the user: in the bubble its pieces show the stage). The game has the GE copy the picture shown into its main memory (0x08ACD138) and
  puts it on the pieces. The renderer's pictures are never in the game's video memory, so the pieces have been black in every test. Now such a copy is kept on the GPU at the Vita's size, and a draw with a texture at
  that address reads it, until the game writes something else there (marks in the game's copy).
- **That was also the "picture the game paints anew every frame"** (0x095CD140, 512x512, tests 150, 353, 354, 379): the copy is 272 rows of the 512, and what changed in each frame was other memory after it. Its full hash in
  each frame and the log lines about it are out. While the pieces are on the screen the port hashed 512 KiB and made the texture again each frame; no longer.
- **Test 384's 15 vertex programs** from the user's Vita are in vita/shaders_embedded; the old ones and the code that compiled them at the first start are out. Instructions: 37 to 69 before, 18 to 48 now (20 fewer in each).
- **Checked on the PC**: half_glow_test.sh ... taken (new): copies of the picture shown, of the one before it and of the one being drawn, then the memory used for another picture: 0 of 288 points wrong.
- **To look at**: go to the world map, leave it by its menu, then a replay with an EX Burst: the background moves; the pieces of the breaking screen show the stage.
- **Result (the user; log 906af67c: the map, then Replay 22 twice)**: both work. Each play kept the copied screen once (143.0 and 217.0 s), and 0x095CD140 is no longer hashed or made anew.
  Second by second the fights ran at 30 fps but for the loading, the menu being open and one second at 28.5.
- **The bloom (the user)**: at full strength it is like the PSP bubble's. He prefers "Weaker bloom". Both switches stay, as a matter of taste; full strength stays the default, his own setting is on his card.

## Test 385 (a switch for the bloom)

Made on test 384 (sent, not known to have been built; its measurement is made on this one). Not a regeneration.

- **"Bloom"** on the display page, on by default, kept (the user: to compare). Off, the tiny copy's alpha is 0 and nothing is added, as until test 383. It can be changed in a fight.
- **"Weaker bloom"**, off by default: half of it (the user, of test 384: "bloom seems too strong", not yet compared with the PSP).
- **Test 384, the user**: the flicker of Edge of Madness' floor "seems to be gone". The EX Burst's background stood still again in a first play.
  - Not the depth move of test 384: three captured frames of an EX Burst come out the same, point for point, with the new move, a 64th of a step and none.
  - Not the texture's sample either: since test 379 that picture is hashed in full in each frame. The log now says of such a picture in how many frames it was drawn and how often it had changed.

## Test 384 (the game's bloom, which never showed; the stage solid for the GPU; Edge of Madness' floor; shorter vertex programs)

Made on test 383. Not a regeneration. The first start compiles about 17 small vertex programs (once).

- **The game's bloom has never been drawn.** In fights and on the map it copies the screen into a tiny buffer (30x17, 60x34 or 120x68 by the stage) and adds that to the screen by the copy's alpha.
  On the PSP that alpha is the stencil: the copying sets it to its reference, 128. Here a draw that tests the stencil left the alpha alone, so it stayed 0 and the alpha test threw the
  whole bloom away. The draw logs of tests 245, 276 and 323 have it in every fight's frame. Now such a draw into an off-screen buffer puts the reference (or 0) into the alpha
  (stencil_into_alpha). By the logs' numbers it adds an eighth of the blurred screen in Replay 17, three eighths at Edge of Madness. Nothing else in those logs reads that alpha.
- **The stage and the fighters were not solid for the GPU.** The same rule (the alpha left alone) took the alpha out of their colour mask, and the game tests the stencil in nearly all of them. A pixel
  that keeps its old alpha needs what is under it, so the GPU shaded what they cover as well. Opaque draws into the screen now write it (nothing reads it).
- **Edge of Madness' floor** (the user: flickers sometimes, at the start): dark rock over a sheet of lava in the same plane, both writing depth. Since test 278 only draws that write no depth were moved
  towards the camera, for the labyrinth's rocks. Now see-through ones that write it are too: a texture with texels neither clear nor opaque. The labyrinth's rocks are solid or cut out
  and stay as they are. The least move is a quarter of a PSP step (it was a 64th for each depth-writing draw before): the reason for so little, the EX Burst background standing still, was
  a texture (test 354).
- **Vertex programs**: a 16-bit vertex colour took about 25 of their 40 to 70 instructions (test 245's stages have them); now a few. All 65,536 values of the three formats: at most 1e-7 off.
- **The last three logs are kept** (vita_platform.cpp, keep_last_logs): log_1.txt is the run before, log_3.txt the oldest. Starting the game again wrote over test 382's fights.
- **Result (log eb02d543; Replay 22 twice, 17, 20, 23)**: the GPU's mean over the fight 25.8 ms in Replay 17 (383: 26.5) and 24.9 in Replay 20 (25.5), the bloom included, lower at every moment
  of Replay 17. Replay 23 came after the profile's five minutes. The rule is met by the two measured.
- **The EX Burst's background, frozen in Replay 22's first play**: not the painted picture (86 changes in the first play, 90 in the second). The sky slides by its texture's offset, which the game's
  stage code moves (three captured frames: -3.20, -4.52, -5.17). **It froze in the first replay after the world map** each time (tests 352, 378, 384); in tests 353 to 355 the replay came straight from
  the save, and it moved. Open: whether the PSP does it too.
- **Checked on the PC**: half_glow_test.sh ... ties (new: lava, rock and glow in one plane, each cut into other triangles, something 2 cm under it): test 383's renderer shows lava in 63% of the floor, this one in
  none of 16 million points but 3, and nothing from under it. ... bloom (new): against the PSP's sum, 0 of 120 colours wrong (383: 21 of 36). The other modes as before.
- **The measurement, fixed before the test**: Replays 17, 20 and 23 with the profile. The mean GPU time over each fight at most 383's: 26.5, 25.5 and 23.1 ms. The user's eye: the bloom against the PSP bubble (Edge of
  Madness, the map), the start of Edge of Madness, the labyrinth's rocks.

## Test 383 (the title's voices: when a save was written; cheats reach the card; the three new programs packed)

Made on test 382. Not a regeneration. The renderer is test 382's.

- **Test 382's log** (26238865; 21 s, the start only): the title loaded GameData02 again, and no title voice (the user: saved, quit, started again, on the 29th). 382 does not have the fix below.
  The 29th is Kuja's (the table at 0x089E07D8, entry 21), and flag 200 is set in both of the user's memory snapshots.
- **Result (the user)**: the title call is heard, and the story scenes keep their voices with Voice off while fighters are silent (382's change). Both kept.
- **The log now says** which save is the newest, its date and the clock's, each time the game lists the saves ("[savedata] newest of ...").
- **deep1, sepia1 and shade2** (tests 380-381) from the user's Vita are in vita/shaders_embedded: no first compile.
- **Test 382's measurement was not made; it is made on this one, by the same rule** (Replays 17, 20 and 23 with the profile).

- **Result, test 382's rule (log 81566463; Replays 23, 20, 17 with the profile): one half met, one half missed.** Below 4x: Replay 17 6.1 s (at most 13.6 wanted; 381 13.6, 380 14.0), Replay 20 14.2 s
  (13.5, 34.9), Replay 23 7.0 s (14.2, 35.7): 27.3 s in all against 380's 84.6. Seconds under 28 in which the game waits for the renderer: **3, one in each fight (at most 2 wanted**; 380 2, 381 5), 25.8-26.9 fps:
  each is a moment's first heavy frames (Replay 17: 50.6 ms on the GPU, 28.4 of it the glow still at full size). The game thread's own: 9, in the same places. Whole fights 29.73 / 29.89 / 29.85 fps
  (380 29.78 / 29.85 / 29.87). By the rule the layer with multisampling comes out; put to the user, who judges by the whole fight: **kept** (the user).
- **When a save was written** (hle_savedata.cpp, saved_time): its PARAM.SFO's date, not its folder's, which the Vita leaves as it was when the folder was made. Test 381's log: GameData00 saved at
  650.27 s, and at 651.51 the title loaded GameData02 as the newest. In every log since 374 the title loaded 01 or 02 at the start, never 00, which the fights save to.
- **The title's voices** (menu overlay 0x89DFD6C, the user's question). Two recordings a character, "Square Enix" with the logo and "Dissidia duodecim" with the title (Garland, the Emperor and Cosmos: only the
  first is in the game's table). Only if: a save was loaded at the start, its flag 200 is set (the Warrior of Light's chapter that ends the 012 story: story_main_scenario_param.bin), and today is the day of its
  date or the day after. Then by the day of the month; Gilgamesh on the 15th (flag 723, unlocked); Prishe on the 11th in hour 11 or minute 11 (727); Gabranth on the 12th in hour 12 or minute 12; Aerith on the 7th,
  17th and 27th in hour 7 or minute 7 (dlc/aerith.bin); the narrator on the 1st in hour 1 or minute 1 (flag 400, 013's last chapter); Cosmos on the weekday kept at save + 0x1DE88; Chaos 5 times in 100 (730);
  the narrator once after flag 400 (flag 75 then says it was heard). Later ones win. Hours are of 12. The title sets the options to their defaults first, so the Voice option does not count there.
- **Aerith as an assist by a cheat** (vita/cheats/ULUS10566.ini; the user has Prologus): her files are on the disc; the game only checks a key among the downloads (dlc/aerith.bin, 2f9c99ab.edat, 0x0885C01C)
  and keeps the answer in the first byte of the object at *0x089D4E14, which the cheat sets. Tried in the cheat engine on the PC (one byte changed, nothing before the object exists), not on the Vita.
- **A build's new cheats reach the card** (vita_platform.cpp, cheats::missing_from): the packed cheat file was copied once and never again. Now those the card's file has not are put after it, off; its own
  cheats and switches stay, and one taken out by hand is not put back. cwcheat_tests: 35 checks.
- The clip tests 163-168 took for the voice (48,707 bytes) is the logo's sound, snd_se_title_appear.at3: the title's voice was never asked for, most likely for the save's date above.

## Test 382 (less depth traffic with 4x multisampling; 4x back sooner; the story scenes' voices with the Voice option off)

Made on test 381. A REGENERATION (two hooks, a hand-written function out). No new program.

- **Test 381's log** (76aa6c0e; Replays 23, 20, 17, 20 again, all with the profile). The user: all works but the end of Replay 17, where Terra summons the orbs. Time below 4x: Replay 20 10.6 s
  (test 380: 35), Replay 23 one drop instead of two, Replay 17 13.6 s (14.0). Seconds under 28 fps: Replay 17 4 (2 by the same count), Replay 20 3 (2), Replay 23 7 (5): **up, so by the
  rule the layer with multisampling was to come out.** Kept for this one test, because the cause was found: 9 of the 14 are the game thread's own (over 33 ms, the same places as in 380), the
  other 5 (380: 2) the GPU's, for the reason below. This test's rule decides.
- **What 4x costs in heavy moments**: each screen scene that loads and stores the depth pays for it four times over (over 2 ms each; a scene with nothing in it 5.3 ms at 4x, 2.0 without). The
  EX finish's last scene: 11.0 ms at 4x, 4.2 without. Each layer splits the screen once more.
- **Depth left alone where nothing uses it** (gxm_renderer.cpp, settle_depth, end_scene, begin_scene, layer_settle): with a layer still to be laid down at the flip, the last scene was ended as
  if others followed, and stored its depth for nobody; a scene that neither looks at the depth nor changes it still loaded it; EX Revenge's and the sepia's pass loaded and stored it. Such a
  scene now gets no depth buffer, so the one in memory stays as it is.
- **The layer from the first slow frame** (the second before); at the orbs' first heavy frame the glow at full size took 31 of 51 ms.
- **4x back at once when the GPU is idle**: 30 frames in a row drawn within 5 ms of their flip, instead of 5 s a level (msaa_level). Not if it was slow again soon after the last time.
- **The story scenes' voices** (the user: the Voice option silences them too, as on the PSP; decouple them). The sound manager (0x088A19B0) switches a group's volume by options 12-14; fighters' and
  scenes' lines are in one group. A scene's line, told by who started it (0x088EAF9C), now keeps the group's volume with the option off (vita/natives/d012_scene_voice.hpp, hooks at 0x088EAFF0 and
  0x088A1500). Fighters' lines obey the option as before. The films' sound never depended on it.
- **Taken out, as planned for the next regeneration**: 0x08894B64 by hand (see TRIED), and the natives' checks of two switches that no longer exist.
- **Checked on the PC**: a whole regeneration with the hooks in place, its changed files compiled for the Vita; scene_voice_test (200,000 volumes, 0 wrong; a planted fault caught); half_glow_test.sh in
  all its modes without, with 2x and with 4x (it caught a first version that left the depth undefined); msaa_level on made-up frame times; the address checker.
- **The measurement, fixed before the test**: Replays 17, 20 and 23 with the profile, against 380: the seconds under 28 fps in which the game waits for the renderer at most 380's 2, and Replay 17
  below 4x for less than 381's 13.6 s. Otherwise the layer goes back to needing multisampling off. The user's eye: the orbs, an EX Revenge, a story scene; its voices with Voice off, a fight's silent.

## Test 381 (the half-size glow with 4x multisampling on; the story scenes' own sepia instead of EX Revenge's grey)

Made on test 380. Not a regeneration. Two new small programs (deep1, sepia1), compiled at the first start.

- **The user, about test 380's log (1eb1116f)**: "what's up with the fmvs?" The pictures in it: two story scenes drawn from models come out in hard black and white. The films themselves
  (413 s on) run at 30 fps.
- **The black and white was the renderer's own EX Revenge pass (since test 144)**. The game has one sepia effect (0x08875B40) with a strength, a brightness, a tint and a switch that inverts the
  grey. Only EX Revenge inverts it (0x08AC9AD0); the story's scenes (0x088E2820, 0x088E0A7C) and one moment of a fight (0x08A4FA34) do not. All begin with the same draw, and that draw was
  all the pass looked at. Now the object (its address at 0x089D6040) says which it is.
- **The scenes' sepia in one pass too** (kSepiaSource, sepia_look): 0.299 red + 0.587 green + 0.114 blue, times the brightness, the tint added, laid over by its strength, in place of the game's
  6 or 7 draws and a copy. What the game puts into that buffer afterwards is drawn again. EX Revenge's pass is unchanged. In the log: "sepia by the renderer's own pass: ...".
- **The half-size glow layer with multisampling** (gxm_renderer.cpp, layer_begin, kLayerDepthSource): it needed multisampling off, because its depth was the screen's own, read as it lies in memory.
  With multisampling a program now copies the screen's depth into the layer's tiles, one for 2x2 pixels: the second nearest (the farthest let smoke eat into hands; the nearest left a rim).
  In a heavy moment the layer comes first and 4x stays; a step down follows only if the frames stay slow (10 frames later). A level comes back only once the layer is off.
- **A fault found on the way, not in any build sent**: the layer's own depth surface shared the screen's memory; it now uses the off-screen scenes' (nothing is kept in either). No more video memory.
- **Checked on the PC**: half_glow_test.sh without, with 2x and with 4x: the layer on against off, at most 0.88 of 255 apart on average and 0.22% of the 8x8 blocks over 8; sepia (new): 72 frames of random
  colours, tints and strengths against the PSP's 5-bit arithmetic, all within the limits; shadow (with EX Revenge), painted, join, late, the address checker; captured frames with the layer forced on.
- **The measurement, fixed before the test**: Replays 17, 20 and 23, the whole fight each, against test 380's log: the seconds with less than 4x must go down (10-19 s a time in 380) and the seconds
  under 28 fps must not go up (Replay 17: 3). If they go up: the layer with multisampling off again, as in 380. In the log: "half-size glow: on in ... frames, with multisampling in ...".
  The user's eye: the same story scene, an EX Revenge, the glow around characters.

## Test 380 (the shadows of the models again: a dozen parts for each)

Made on test 379, which the user had not reported on. Not a regeneration. No new program.

- **The user**: the models' shadows back, with the tiny parts left out: limbs, and what hangs on a body, like capes.
- **What 378 wasted**: a solid for each bone of each draw (up to 144 for a fighter of 93 draws), 14 points and 24 triangles each, for every fighter in view; six vertices of every draw read
  each frame to see that it was the same.
- **Now** (gxm_renderer.cpp, shadow_model_draw, choose_parts): all that hangs on one bone is one part, whichever draws it is in (their matrices are the same); the 12 with the longest
  sides are chosen once for a model. Each frame only their points are moved (150-180 for a frame's fighters, 2,000 for one before), and each part's outline from above, a few corners, is
  drawn with a soft edge. A draw without such a point costs a look at a list. Characters narrower than 64 pixels, things without bones and models in their first frames keep the game's
  shapes. The rest as in test 379: 64x64 a shape, no blurring pass, twice as dark in fights.
- **How like the model**: the softened silhouettes of captured fighters against those of all their triangles, 12 parts: 8-29% of the darkness lies elsewhere, 42% for one with a thin sash (the
  part is a filled shape, the sash is not).
- **The cost, counted on the PC** (cycles in the shadows' code on captured frames, the GPU's part left out), above the game's shapes alone: a map frame with 3 characters about a quarter
  of test 378's, Replay 17 about a third. By 378's log that would be about 3 ms on the drawing thread near the teleports (12) and 1 ms in Replay 17 (3): estimates.
- **Checked on the PC**: half_glow_test.sh ... shadow, with bodies of three parts again (80 frames without, with 2x and with 4x, 35 million pixels, at most 2 wrong in a frame), painted, join,
  late, the address checker, real frames of the map and Replay 17.
- **The measurement, as fixed for test 379**: Replay 17 with the profile: the GPU at most 27.2 ms and the drawing thread at most 25.5 ms on average; the map near the teleports without the
  slowdown; the user's eye. Over it: test 379's shapes. In the log: "shadows: ... on the screen a frame, of ... parts".
- **Result (log 4c2df019): kept.** Replay 17's fight: the GPU 26.83 ms (at most 27.2), the drawing thread 23.9 ms (at most 25.5; 377 25.5, 378 28.6), 29.86 fps, 3 seconds under 28.
  The shadows 1.22 ms of GPU time (377 1.63, 378 2.39). The map: 30 fps from 47 to 90 s, the drawing thread 18-24 ms, with 2-4 shadows on the screen; the 6-7 of test 378's slow stretches
  did not come up. No memory refused; EX Revenge leaves out 1-2 draws a frame again. Replay 20 was the second battle, not the first. Nothing said yet about the looks.

## Test 379 (the shadows from the game's own shapes, soft, darker in fights; the EX Burst background; the copy's memory)

Made on test 378. Not a regeneration. No new program (soft1 is deleted).

- **Test 378's log** (D012.zip, f2bca6fb; the map, Replay 20 twice, Replay 17 with the profile, begun again at 519 s): Replay 17's fight at 29.50 fps, 18 seconds under 28 (377: 29.88 and
  2); the GPU 27.56 ms on average, at most 27.2 wanted: **not met**; the drawing thread 28.6 ms (377: 25.5). **The solids are out, by the rule**: the game's own pieces take their place.
- **The map's slowdown near the glowing teleports was the solids too**: with 6 or 7 bodies in view the drawing thread took 38-44 ms a frame (26-29 elsewhere), GPU 25-26. "comparing with the
  batch" (where they were moved) and "entering a draw" (where they were drawn) went from 9% of its time to 35-40%. The estimate given to the user (well under 1 ms) was wrong by ten times.
- **The shadows now** (gxm_renderer.cpp, "The fighters' shadows"): each of the game's pieces is an ellipse seen from above; it is drawn with a soft edge made of its own triangles (no
  blurring pass), 64x64 for a shadow, and looked up as before, a pixel for 4x4 of the screen's. New every frame. No bones, no model, nothing done for a fighter's draws but the stencil's mark.
- **Darker in fights**: twice the game's strength. A fight is told from the map by the round pieces of the map's things: in all 26 captured map frames, in none of the 11 of fights.
- **The EX Burst's background stood still in Replay 20's first play**: the picture the game draws for it (0x095CD140) was noticed to change only at 307.15 s; 51 of its pictures were shown
  (65-76 in older tests). Since test 354 such a texture was hashed in full only once a change had been found, which is looked for one frame in 32. Now a large 16-bit picture in rows is
  hashed in full from its first use. half_glow_test.sh ... painted: 17 of 65 frames showed an older picture with test 378, none now.
- **EX Revenge lost some draws in test 378**: its shadow pictures took 1.3 MB more of video memory, and the 4 MB for copies of a buffer read while drawn into was refused ("no memory for
  d012_feedback"; 4-6 draws a frame left out, 1-2 in test 377). The shadows now take 0.5 MB (377: 0.75), and the copy goes to main memory if video memory is full.
- **Checked on the PC**: half_glow_test.sh ... shadow (80 frames, 35 million pixels, at most 1 wrong in a frame), painted, join, late, the address checker, real frames of the map and Replay 17.
- **The measurement, fixed before the test**: Replay 17 with the profile: the GPU at most 27.2 ms and the drawing thread at most 25.5 ms on average; the map near the teleports without the
  slowdown; the user's eye: the shadows in a fight, Replay 20 as the first battle, an EX Revenge.

## Test 378 (the shadows soft and drawn anew every frame; EX Revenge's grey stage back)

Made on test 377. Not a regeneration. Two small programs are compiled at the first start (shade2, soft1; shade1 is deleted).

- **Test 377's log** (D012.zip, c7395455; the map, Replay 17 twice, the second time with the profile, Replays 23 and 20): Replay 17's fight at 29.88 fps, 2 seconds under 28; the GPU
  27.25 ms on average, at most 27.2 wanted: **not met, by 0.05**. The silhouettes 0.96 ms a frame, the shadows' picture 0.67. The depth reads back right on the console (4096 of 4096).
- **The user**: the shadows are blocky, lag behind (a silhouette every second frame with two fighters), and their edges do not look soft. EX Revenge's stage is a flat grey; the EX Burst is right.
- **EX Revenge**: a fault of test 375's shadows, in every build since. Its first draw puts the screen's picture, by a palette, into the shadows' buffer, over them. The shadows' code took it
  for a shadow's draw it did not know and left it out (the log at 548 s says so), so EX Revenge's own pass never began, and the game's effect worked on an empty buffer: a white
  stage, less a quarter. Such a draw now ends the shadows' part of the frame and goes on to EX Revenge's pass. Nothing else of it is changed.
- **No model is drawn twice any more.** For the triangles of a part of a model that hang on one bone most, their farthest points in 14 directions are chosen once and joined into a closed
  solid; each frame the points are moved as the vertices are, with their own bones' weights (gxm_renderer.cpp, shadow_solids). Counted on captured frames: 26 to 144 solids for a
  fighter in place of 5,400 to 9,400 vertices, and from above nearly the same shape. So every fighter's silhouette is new every frame. A high-poly model costs hardly more.
- **Soft edges**: all silhouettes lie in one picture; a second pass halves it and blurs it (about 0.28 of the game's units from dark to light, a seventh of a fighter's height).
- **Less blocky**: the shadows' picture has a pixel for 2x2 of the screen's (4x4 before), and only where a silhouette can fall; one read of the silhouette for each instead of four.
- **When a model appears** its solids are made over a few frames; until then it has the game's own pieces.
- **Checked on the PC**: half_glow_test.sh ... shadow, now with EX Revenge's frames and shadows with soft edges: 80 frames without, with 2x and with 4x, 35 million pixels, at most 1 wrong
  in a frame. join, late, the address checker, real frames of the map and Replay 17. Not covered: the programs as the console compiles them, and the cost.
- **The measurement, as in test 377**: the user's eye, on the map, in a fight and in an EX Revenge; Replay 17 with the profile: the GPU at most 27.2 ms on average. Over it: the game's own
  pieces in place of the solids, softened the same way. In the profile: "silhouettes", "softening" and "shadows"; in the log: "shadows: ... silhouettes of ... solids a frame".

## Test 377 (shadows of the models themselves)

Made on test 376. Not a regeneration. One small program is compiled at the first start (shade1; shadow1 and shadow2 are deleted). An earlier package with this number (the game's shapes in a
quarter of the reads) was never built; this one takes its place.

- **Test 376's log** (330f310f; the map, Replay 17 with the profile): the GPU 27.56 ms on average over the fight, test 375's 26.71 aligned the same way (its notes say 26.7): **+0.85,
  at most +0.5 wanted: not met.** 29.84 fps and 4 seconds under 28 (375: 29.89 and 2). The stencil reads back right on the console (4096 of 4096), 4x held to the same place in the
  fight. The shadows' picture took 2.19 ms a frame; the buffer 0x0CC000 1.35 ms less than in 375; the screen 0.14 more.
- **Now** (gxm_renderer.cpp, "The fighters' shadows"): the game's solids are not drawn, only noted: who has a shadow, where, how dark, how far down. A fighter's own draws, which come after
  them, are kept a second time, seen from straight above, and give a black silhouette of 128x128. Where the game lays its shadows on the screen, the screen's depth says where in the world
  each point is, and the silhouette above it whether it is in the shadow. The darkness is the game's; the lowest fifth of the 5 units fades out.
- **What keeps it cheap**: one fighter's silhouette a frame, in turns (in between it moves along with the fighter); only draws that write depth; nothing for shadows off the screen;
  the fighter's vertices are read again, not made again; only the part of the screen under a shadow is worked on, at a pixel for 4x4.
- **Without a body on the screen or without bones** (things on the map): the outlines of the game's own pieces, kept while they stay the same.
- **Effects have none**, as in the game: it draws no solids for them.
- **Checked on the PC**: half_glow_test.sh ... shadow is new: a floor, platforms, up to four moving fighters and a ring, against a picture worked out from their places: 80 frames without,
  with 2x and with 4x, 35 million pixels, at most 1 wrong in a frame. join, late, the address checker, and real frames of the map and Replay 17 (half_glow_test.sh ... replay). The shadows
  lie under the feet there; captured fights hold no stage, so a fight's floor has not been seen. Not covered: the program as the console compiles it, and its cost.
- **The measurement, fixed before the test**: the user's eye, on the map and in a fight; Replay 17 with the profile: the GPU at most 27.2 ms on average (test 375: 26.7). Over it: the game's
  own pieces in place of the silhouettes, the rest stays. In the profile: "silhouette" and "shadows"; in the log: "shadows: ... silhouettes of ... batches a frame".

## Test 376 (the shadows softened as on the PSP)

Made on test 375. Not a regeneration. One small program is compiled at the first start.

- **Test 375's log** (b4033703; the map, Replay 17 with the profile). **Kept**: the GPU 26.7 ms on average over the fight against test 374's 28.9 (at least 1 lower wanted), 29.89 fps,
  2 seconds under 28. Every volume was known: 20 a frame in the fight, 88 on the map; no "not known" line.
- **The user, against the game on a PSP bubble**: the shadows are there on the PSP and have that shape, but were too hard and too dark here. The game's shrinking averages 2x2 of
  the PSP's pixels, and its stretching blends those: thin parts lose much of their grey, which test 375 left out.
- **Now as on the PSP** (gxm_renderer.cpp, ShadowPicture): the volumes write no colour; each leaves its grey in the stencil (6 bits; the later of two stays, as in the
  game's buffer). When the screen's scene has ended, which it does right after for another effect, 4x4 of the screen's pixels at a time are averaged from the
  stencil into a picture of 240x136, only where the volumes are; the screen's next scene takes it off, stretched, but for the fighters.
  - What the game draws between its quads and that point (a few added glows) has the shadow taken off after instead of before: the same sum.
- **The stencil read as a texture**: at the start a square of a known grey is drawn, averaged and looked at ("shadows: the stencil read back from tiles: 4096 of 4096
  right"). If tiles cannot be read, the screen's depth is laid out in rows, which test 263 found right on the console and test 171 no slower. If neither, no shadows, and
  the log says so.
- **The off-screen scene of one black quad** (test 375's log: 1.95 ms at the frame's start) goes with the draw after it again: the screen's scene is given to the GPU
  before the open buffer's.
- **Checked on the PC**: half_glow_test.sh ... shadow, now with the shrinking and stretching in what it compares with: 200 frames without, 60 with 2x and 80 with 4x, within 2
  of 255; join and late as before. Not covered: the program as the console compiles it.
- **The measurement, fixed before the test**: the user's eye against the PSP bubble; Replay 17 with the profile: the GPU at most 0.5 ms above test 375's 26.7.

## Test 375 (the fighters' shadows drawn, in place of 3 ms of nothing; one anti-aliasing switch, 4x)

Made on test 374. Not a regeneration.

- **What this renderer has called "the outlines" (0x040CC000) are the fighters' shadows, and they never showed.** They are shadow volumes: each part of a body has a
  plain solid, drawn twice (draw logs of tests 327 and 346): its far side sets the stencil where the stage hides it, its near side is grey where that
  is set. On the PSP the buffer shares the screen's depth, and the GE's stencil is the frame buffer's alpha. Here the buffer had an empty depth of its own (GXM's
  background, 1.0, which nothing is in front of) and there was no stencil: it stayed black. It was still cleared, shrunk and taken off the screen every frame.
- **Now** (gxm_renderer.cpp, Shadows): the volumes go into the screen's own scene, against its depth, with GXM's stencil; the grey comes off at once (a quarter, as
  the game's quads have it: 0x3F of 255, read from them). The buffer's clear, its shrinking (two scenes a frame) and the four quads over the screen are left
  out.
  - Not on the fighters, as on the PSP: the game marks them in the stencil as it draws them, and so does this (only while there are shadows).
  - Two parts of a body do not darken twice. Where parts of different greys lie over each other the first counts, on the PSP the last.
  - The edges are sharp (multisampled). The PSP's are softened by the shrinking.
  - A kind of draw in that buffer that is not known is left out and said in the log ("shadows: ... not known").
- **Expected**: in test 374's log the buffer's two scenes took about 2.3 ms on the GPU, and the quads read half a million pixels besides. The third scene on it (the screen
  shrunk to 30x17, 0.9 ms) is another effect's and stays.
- **Checked on the PC**: half_glow_test.sh FRAMES SEED SAMPLES shadow (new; the software GXM has a stencil now): made-up stages, fighters and volumes, against what the PSP
  makes of them worked out pixel by pixel: 250 frames without and 100 with 4x, right (but for the seams of that GXM's own triangles). Test 374's renderer fails
  it: no shadow in any. Two planted faults (fighters not left out; parts darkening twice) fail. join and late as before. Not covered: draws whose
  vertices the GPU does, which the game's volumes are, and how GXM's stencil behaves on the console.
- **Test 374's log** (c366434b; Replay 17, Replay 23 and the map, 4x on). **Kept**: Replay 17's whole fight 29.90 fps, 1 second under 28 (at most 8 allowed),
  the GPU 29.0 ms on average. 4x was off for about 14 s at the end of Replay 17 and twice for about 15 s in Replay 23 (29.71 fps).
- **"Anti-aliasing" in place of "2x" and "4x anti-aliasing"**, on by default: 4x from the start, 2x or none while the GPU is behind. 2x alone is no longer a
  choice; it is also what is used if 4x has no memory.
- What the measuring costs: the GPU profile, while recording, 0.3-0.4 ms a frame of the game thread and 0.01-0.11 fps (Replay 17 with and without, tests 372 and
  373, one run each), nothing otherwise. The counters' plugin: 18 system calls a frame, not measured.
- **The measurement, fixed before the test**: Replay 17 once with the profile, anti-aliasing on, against test 374's run. The rewrite stays if the shadows look right and
  the GPU is at least 1 ms lower on average over the fight, or 4x is on for longer.

## Test 374 (4x multisampling has its memory)

Made on test 373. Not a regeneration.

- **Test 373's log** (53678732; Replay 17 three times: without the profile, with it and 2x off, with it and both switches on). Over the whole fight:

  | | 370 | 372 | 373 | 373, profile | 373, 2x on |
  |---|---|---|---|---|---|
  | GPU, mean ms | 24.4 | 18.5 | - | 21.0 | 24.2 |
  | drawing calls ("draw"), ms | 10.4 | 13.5 | 10.3 | 10.5 | 10.5 |
  | fps | 29.86 | 29.70 | 29.89 | 29.88 | 29.88 |
  | seconds under 28 | 4 | 7 | 2 | 4 | 3 |

  - **4x never ran**: its depth buffer (8 MiB) was asked for in the menu, when about 3 MiB of video memory were left. The run was 2x all along.
  - Both switches off: the drawing calls are back (10.5, at most 10.9 wanted); the GPU missed its rule (21.0, at most 20 wanted).
  - **Correction to tests 372 and 373's notes**: the depth before the sky saved the GPU about 2.4 ms, not 0.3 (372 against 373, the same programs with and
    without it), and the programs about 3.4, not 5.5. The estimate from one log's windows was wrong. It stays out: with it the fight had more slow seconds,
    not fewer, and the GPU has the room.
  - 2x costs 3 ms of GPU time in Replay 17 now and no fps.
- **The 4x depth buffer is made at the start**, whether or not 4x is on, and the textures' memory is 36 MiB in place of 40: as much video memory in all as before.
  Nothing is allocated when the switch is turned.
- **Checked on the PC**: half_glow_test.sh at 4x, 2x and without: as test 373's.
- **The measurement, fixed before the test**: Replay 17 once with both switches on and the profile over the whole fight, against test 373's run with both off (4 seconds
  under 28 fps): 4x stays on the page with at most 8.

## Test 373 (the depth before the sky out, the new programs shipped, 4x multisampling where there is room)

Made on test 372. Not a regeneration.

- **Test 372's log** (2x off; the map, then Replay 17 twice, the second time with the profile). Over the whole fight, lined up by the game thread's time:

  | | 370 | 371 | 372 | 372, profile |
  |---|---|---|---|---|
  | GPU, mean ms | 24.4 | 19.2 | - | 18.5 |
  | drawing calls ("draw"), ms | 10.4 | 16.9 | 13.3 | 13.5 |
  | fps | 29.86 | 29.02 | 29.81 | 29.70 |
  | seconds under 28 | 4 | 31 | 4 | 7 |

  - **Ahead missed its rule** (at most 1.5 ms more drawing than 370, at most 4 seconds under 28) **and is out**: 2.8 ms a frame on the drawing thread. Of the GPU's 5.8 ms
    gain it has about 0.3 (+-0.2; from the 26 five-second windows, by what it covered in each); with it at rest the gain was 4.4.
  - **The programs are the gain** (about 5.5 ms) **and stay.** 21 of 23 came out shorter: 186 -> 138 instructions in all.
  - What is left under 28 fps in Replay 17 is mostly the game thread's (33-40 ms in those seconds).
- **The new programs come with the build** (vita/shaders_embedded, compiled on the console by test 372's first start): nothing is compiled at the
  first start. The first of the two ways was never longer than the second, so there is one source again (kFragmentSourceHalf). Tests 371 and
  372's files are removed from ux0:data/D012/shaders.
- **"4x anti-aliasing"**, a new switch under "2x anti-aliasing", off by default. With both on: 4x, down to 2x after two slow frames close together, and to none if it
  is still slow; up a step after 150 frames in a row without one, later each time it does not hold (up to 1800). With it off, 2x works as it did
  (the same in 3 million made-up frames). Its depth buffer is 8 MiB of video memory in place of 4, made when it is first chosen.
- **Checked on the PC**: half_glow_test.sh ... join, 2x and 4x now held on through the test's slow frames (until now they were off for most of it): 5 seeds at 2x and 4x the same but for edges,
  which differ by at most 8 of 255 where a scene ends (each end averages the samples), and seed 8 without the same bit for bit. 4x against
  none: over 8 of 255 apart only on edges. The one source against test 372's first way: the same text for 30 variants.
- **The measurement, fixed before the test**: Replay 17 twice, with the profile over the whole fight: both switches off, then both on.
  - Off: the drawing calls back within 0.5 ms of 370's 10.4, the GPU at most 20 ms on average.
  - On: 4x stays on the page if it has at most 4 more seconds under 28 fps than the run with both off, and nothing looks wrong.

## Test 372 (371's sky without its cost on the CPU, and all the half-precision programs rewritten)

Made on test 371. Not a regeneration. The first start compiles 46 small programs once.

- **Test 371's log** (b977fa70; Replay 17 once, the whole fight, and the map). **The GPU got faster, the frame rate dropped**: the GPU's mean over the fight went
  from 24.2 to 19.5 ms, but the drawing thread's from 8.7 to 17.8 ms a frame. 29.86 -> 29.02 fps, seconds under 28: 4 -> 31, slowest 23.7. The cause is not the programs
  but Ahead's own work: it put up to 16,000 vertices a frame through the draw's transform on that thread, on the map too, where it gained next to nothing.
- **Ahead without looking at vertices** (gxm_renderer.cpp, AheadMesh): a model's triangles are kept in runs of 16 with the box around each, made once per
  model that stays in the vertex pool (at most 3000 new vertices a frame). A frame then tests boxes. Only the see-through layers' runs on the screen, and
  opaque runs that go through the eye's plane (a floor under the camera; at most 1000 triangles a frame), are looked at by triangle.
- **It rests where it doesn't pay**: after 30 frames in a row with under 50,000 pixels put ahead, 120 frames without.
- **All 23 half-precision fragment programs written again** (kFragmentSourceLean), in place of test 371's four: half precision throughout, no
  separate alpha put back after each step. Each is compiled two ways and the one with the fewest instructions taken, the old one if neither is
  shorter. The log says how many each has. Test 371's own files are removed from ux0.
- The log line "screen passes" also says how long Ahead takes a frame and how often it rested.
- **Checked on the PC**:
  - Against test 371's own code on a made-up sky and stage (16,044 vertices), draws with their transform as the GPU gets it: from 4000 random cameras the same nearest
    depth each time, and of 4.8 million triangles put ahead none that isn't in front. It takes a seventh of the time.
  - half_glow_test.sh: 7 seeds, without and with 2x, join, join glow and late: each picture the same bit for bit; with the box test loosened it fails.
  - The new programs' source run as C++ against the old one's: 35 variants, 200,000 random inputs each, the same (in full precision). Not covered:
    how they compile and what half precision does to them, which only the console shows.
- **The measurement, fixed before the test**: Replay 17 once, "2x anti-aliasing" off, the profile over the whole fight, then the map for a minute. Against test 370's
  log over the whole fight: the drawing thread at most 1.5 ms above its 8.7, no more than its 4 seconds under 28 fps, the GPU at most 20 ms on average, and nothing looks
  wrong. If the drawing thread or the seconds miss, Ahead goes out.

## Test 371 (the sky: not shaded where the stage covers it, and shorter programs)

Made on test 370. Not a regeneration. The first start compiles 8 small programs (about half a second each, once).

- **Test 370's log** (e4b7d434; Replay 17 once, 2x off, the whole fight recorded). **Kept**: over 125-155 s into the fight, every frame, 24.5 ms on the GPU,
  against 25.9 / 26.3 / 26.7 for test 369's runs with it on (1.8 lower on average, 1 wanted) and 28.2 for the one without.
  - Whole fight: 21-28 ms, 30-31 in the heaviest five seconds; 29.86 fps, 4 seconds under 28.
  - The screen's depth is loaded once and stored once a frame (was five trips); about 8 batches a frame unseen; the kept picture is drawn in about a third
    of the frames.
- **Where the sky's 10 ms go.** The shipped programs disassembled: the GPU's time for a full screen is the number of its program's instructions (16 for the sky, plus
  the blend: 5 ns a pixel; the outlines' 2: 1 ns). And the game draws its sky first, three see-through layers over the whole screen, then the stage
  over it, so what the stage covers was shaded for nothing.
- **The stage's depth before the sky** (gxm_renderer.cpp, Ahead): the triangles of opaque draws that come after the sky are put before it in the screen's
  list, without fragments (only their depth). The GPU then leaves the sky's pixels under them out before it shades them; the stage is drawn in its
  place as before.
  - The picture is the same as long as such a triangle is nearer than everything see-through that wrote depth before it. That is looked at for each
    triangle, each frame, on the drawing thread, with the draw's own transform; those that are not are left where they were. Skinned
    draws are not looked at, and after a see-through one of those nothing more is done in that scene.
  - They lie a quarter of a PSP depth step further away, so that a rounding cannot hide the stage behind its own depth.
- **Shorter programs** for the four commonest (textured, colours doubled; with and without fog, with and without alpha test): the vertex colour in half precision
  from the start, and no putting the alpha back after each step. Written two ways; the one that compiles to fewer instructions is taken, and the old
  one if neither is shorter. The log says how many each has.
- The log line "screen passes" says how many draws, triangles and pixels went ahead, and how many triangles were not in front.
- **Checked on the PC**: half_glow_test.sh ... join, now with see-through layers behind everything and opaque things over them, some of them behind: 14 seeds, each
  picture the same bit for bit; without the test for "in front" it fails. Not covered: draws whose vertices the GPU does (their transform is the one
  the GPU profile's pixel count has used), and the new programs, which only the console can compile.
- **The measurement, fixed before the test**: as in test 370 (Replay 17 once, "2x anti-aliasing" off, the profile over the whole fight), every frame's
  GPU time over the whole fight against test 370's log at the same moments. It stays if that is at least 1.5 ms lower and nothing looks wrong.

## Test 370 (depth only where it is looked at, no pictures nobody reads, the GPU profile for a whole fight)

Made on test 369. Not a regeneration.

- **The screen's depth** (gxm_renderer.cpp, settle_depth): every screen scene stored it and every one but the first loaded it, whether or not anything looked
  at it. Test 369's profiles have five such trips a frame with three screen scenes. Now a scene's batches are known when it goes to the GPU: the
  depth is loaded only if one looks at it before the whole of it is cleared (the HUD's scene starts with such a clear), and stored only if it changed
  and the frame goes on. The guess by the last 60 frames is gone (what is left of it, State::split, only says whether the glow layer may be used).
  Batches that write no colour and whose depth nothing looks at are left out.
- **The 256x128 picture of the screen** (0x1A2000, 0x166000): the game keeps one each frame before the HUD, for effects that bend what is behind them, which read
  the last frame's. It was drawn for 60 frames after each read, and breaks the screen's scene in two. Now for 3, and when an effect starts reading it
  again after that, it is drawn then, from the last frame's picture (with the HUD in it, for that one frame). Only for buffers of at most 4 draws a frame.
- The outline's strips on 512x288 (4 pixels around instead of 8).
- **"Fewer, smaller passes" is out of the settings**, always on.
- **"Record GPU profile"** goes on until it is chosen again, 5 minutes at most (was 40 s), with a probe frame every 4 s (was 2), and ends with one line for
  the whole recording: frames, their mean GPU time, how many over 33.3 and 40 ms.
- The log line "screen passes" has the depth's loads and stores, the batches left out and the pictures left out and drawn late.
- **Checked on the PC**: half_glow_test.sh ... join with depth clears of the whole screen and parts of it, once and twice, 13 seeds without or with 2x, each picture the same bit for
  bit; ... late: the kept picture drawn always against only when read, the same; planted faults (no late picture; depth clears left out though
  something looks) fail.
- **The measurement, fixed before the test**: Replay 17 once, "2x anti-aliasing" off, the GPU profile from the fight's start to its end. Compared with test
  369's log over the same moments of the fight (the "[gpu] per frame" averages of its last 30 seconds, 24.7 / 27.5 / 27.8 / 34.2 / 25.5 / 19.1 ms, lined up
  by the game thread's time): it stays if they are at least 1 ms lower on average and nothing looks wrong. The whole recording is the base for
  step 5.

## Test 369 (the outline copy gone, off-screen scenes their own size, settled settings out)

Made on test 368. Not a regeneration.

- **Test 368's log** (f0a0d143; Replay 17 with "Screen in fewer passes" on, off, on; the last three GPU profiles). **Missed**: the median of the probe
  frames' GPU time is 24.4 / 25.7 / 26.4 ms, at least 1.5 lower wanted in both runs with it on.

  | | on | off | on |
  |---|---|---|---|
  | median, ms | 24.4 | 25.7 | 26.4 |
  | most (Holy), ms | 40.4 | 42.2 | 40.9 |
  | slowest seconds of Holy, fps | 24.3-25.0 | 23.6-24.8 | 24.5-25.8 |

  - Passes went from about 5 to 3, but the outline buffer's copy took 1.7-2.0 ms against 0.9, and its scene of two draws 0.9-1.0 against 0.3.
  - Not like for like: 2x multisampling (2-3 ms) was on for most of both runs with it and off for most of the one without.
  - It stays for one more test, because what took longer is what this test removes, and that is built on it.
- **No copy of the outline buffer** (gxm_renderer.cpp, swap_memory): the game shrinks 0x040CC000 (480x272) into its own corner in four strips, which read
  what they draw over. Until now the whole buffer was copied first (1024x544) and the strips read the copy. Now the buffer goes on in the copy's
  memory, and what it held is the copy.
  - Only what was drawn since is in the new memory (Offscreen::valid). A draw that needs more gets it from the old memory first (complete): all of
    it, or, when a filter reads a little past the edge, 8 pixels around. The next frame's clear makes the buffer whole again.
  - Only for a 2D draw that covers its rectangle whatever was there (no blending, tests or masks), and not while something larger is copied
    to that memory (60 frames after it): those buffers are copied as before.
- **Off-screen scenes on targets of their size** (BufferScene): an off-screen scene's batches are kept until it is left, so what it reaches is known. A 2D
  draw reaches as far as its vertices, not its scissor. The strips go on 512x288 (a new target) instead of 1024x544, the scene of two draws (the screen shrunk
  to 30x17) on 128x128.
- Both behind the setting of test 368, now "Fewer, smaller passes" (on at every start). The log line "screen passes" also counts the buffers read
  while drawn into: in other memory, edges, completed, copied.
- **Settings out**, their "on" fixed: "Opaque by texels" (kept since 353), "Half-size glow" (363), "Bypass: bone runs" (348), "Model packets" (358). Left on
  the pages: 2x anti-aliasing, Fewer, smaller passes (until it is measured), Full speed clocks, Cross confirms, Identical costumes, the overworld camera's two,
  and, for developers, Hand-written functions (tells whether a fault is a rewrite's). At the next regeneration the natives' checks of the two bypass
  switches go too (d012_matrix_bypass.hpp, d012_native_draw.hpp), with 0x08894B64's hand-written form.
- **Checked on the PC**: half_glow_test.sh ... join, now with the fight's own shrinking and what follows it, draws into and over the edge of the shrunk
  part, the tiny scene, the screen read into itself, and each buffer shown whole at the end: 14 seeds without or with 2x, on against off the same bit for bit;
  on one of them the same pictures as test 368's renderer; two planted faults (nothing completed; the copy's memory reused under the held draws) fail it. Draws whose
  vertices the GPU does are not in that test. VitaSDK's compiler passes the renderer, the platform and the camera files.
- **The measurement, fixed before the test**: "2x anti-aliasing" off for the whole session. Replay 17 with "Fewer, smaller passes" on, off, on, "Record
  GPU profile" started about 2 minutes after choosing the replay. Counted: the probe frames from 125 to 155 s after the battle is installed (Holy is
  at 139-146). It stays if their median GPU time is at least 1.5 ms lower in both runs with it on than in the one without, and the game shows no new
  fault. Otherwise all of it goes, test 368's part included.

- **Test 369's log** (4f827c44; Replay 17 on, off, on, on; 2x off throughout; profiles started at different moments, lined up by the game thread's time each
  second: the fight's clock agrees to 0.6-0.8 ms of it). **By the rule: missed.** Median of the probe frames 125-155 s into the fight 26.1 / 27.1 / 25.0 /
  26.6 ms: 1.0, 2.1 and 0.5 lower, 1.5 wanted in each.
  - The rule was a poor one: a probe frame every 2 s, so 13-15 of them, at other moments in each run, and the median lies between the fight (26-30) and
    its end (19-22). The GPU time of every frame of the same stretch (about 730 a run; not what the rule named): 2.3, 1.8 and 2.4 ms lower.
  - Slowest second 25.5 / 23.6 / 25.8 / 25.5 fps. The screen's scenes 20.4-21.4 ms against 23.5, the copy 0 against 1.2, the outline buffer's 3.7-4.0
    against 2.6 (they take longer at the frame's start).
  - The copy's strips drew on 512x512, not 512x288: complete's 8 pixels are too many (146 rows); 4 fit.
  - **Kept** (the user), and its switch is out.
  - Over the whole fight (all but the profiles have no GPU time) the frame rate is 29.82 / 29.74 / 29.78 / 29.81: both hold 30 but for 4-6 seconds, of which one or
    two are the game thread's (38 ms) and three the GPU's.

## Test 368 (the screen in fewer passes: the pipeline rewrite's first step)

Made on test 367. Not a regeneration.

- **Test 367's log** (b61fa404; the map with 2x on, off, on, off, on; Replays 23 and 17 once each).
  - The map holds 30 fps either way; "to drawn" 4-6 ms with 2x, 3-5 without (under 25 wanted).
  - Replay 23: 10 seconds of the fight under 28 fps (at most 14 wanted). **Replay 17: 9, at most 8 wanted: missed by one.** Two of the nine are at a
    switch off (454.8 and 488.0 s); in the others 2x was off already or the game thread was the limit. Holy's orbs up close: 23.2 fps at the least in
    Replay 17 and 24.5 in Replay 23, as without 2x. The user: keep it on.
  - 2x was on for about half of each fight. Twice it came back for less than a second (497.2 and 541.9 s).
  - Startup (the user: longer? then: maybe not): not in the log. The game starts at 5.6 s (5.7-6.1 in tests 363-366), the autosave message comes at 10.6 s
    (10.6-11.3).

- **Why**: the game leaves the screen several times a frame to draw into a buffer of its own. By the draw logs (test 323) and GPU profiles (352,
  356, 363) a fight's frame is: stage and characters; [characters' outlines into 0x040CC000]; the characters' last parts; [that buffer
  shrunk, from a copy of it]; the outlines taken off the screen; [the screen shrunk to 30x17]; effects; [the screen into 256x128]; HUD.
  Each return is a scene of its own, which stores the screen's colour and depth and loads them again (0.5-1 ms with next to nothing in it, and twice
  the depth with 2x multisampling). Only the last two need the screen as drawn so far.
- **What** (gxm_renderer.cpp, ScreenList): the screen's batches are kept in a list instead of going to GXM. An off-screen buffer's scene is drawn at once,
  before them. The list goes out as one scene when something reads the screen, when a buffer (or the copy) that it reads is about to change, when the glow
  layer or EX Revenge's pass needs it, and at the flip. In a fight 4-5 screen scenes should become 2-3.
  - Uniform values are written into the frame's own memory (the end of the index buffer) instead of GXM's ring, since the draw comes later.
    The same values in a row are written once, across scenes too.
  - The depth moves for ties count the game's passes as before, so the picture is the same.
  - The GPU starts a frame later: "to drawn" will be longer in the log even where nothing is slower.
- "Screen in fewer passes" in the settings (on at every start), and a log line: "screen passes: N in the game's frame, N given to the GPU".
- **Checked on the PC**: half_glow_test.sh FRAMES SEED SAMPLES join: frames with buffers drawn, read, blurred into themselves and laid over the
  screen in any order, on against off, without and with 2x: every picture the same, bit for bit; a planted fault (a buffer changed
  under the list) fails it. The draws whose vertices the GPU does are not in that test.
- **The measurement, fixed before the test** (changed before any run: the first form took the fight's first 40 seconds, which Holy is not in):
  Replay 17 with it on, off and on, "Record GPU profile" (40 s) started about 2 minutes after the replay is chosen. Holy's orbs are up close
  139-146 s after the battle is installed (tests 364-367's logs). It stays if the median of the probe frames' GPU time is at least 1.5 ms lower in
  both runs with it on than in the one without, and the game shows no new fault. Looked at besides: the slowest seconds during Holy.

## Test 367 (2x multisampling everywhere, off by itself while the GPU is behind)

Made on test 366. Not a regeneration.

- **Test 366's log** (e3c2c3d7; Replay 17 with 2x multisampling, then without; Replay 23 the same). **Missed in Replay 17** (at most 14
  seconds under 28 fps wanted, 16 in Replay 23). The user: 2x looks fine.

  | | 17, 2x | 17, off | 23, 2x | 23, off |
  |---|---|---|---|---|
  | seconds under 28 fps | 18 of 139 | 5 of 140 | 15 of 76 | 11 of 76 |
  | seconds with a frame over 50 ms | 32 | 16 | 13 | 7 |
  | slowest second, fps | 17.8 | 23.2 | 18.6 | 24.2 |
  | mean fps | 29.3 | 29.7 | 28.7 | 29.4 |

  Most of the difference is in the moments with much glow; between them both hold 30.
- **The maps had lost their multisampling.** Their frames are split into several screen scenes like a battle's, and test 114 took 4x out of all
  such frames because Replay 17 had slowed down; the map was not looked at. Every map since had none, while the README said "outside
  battles".
- **2x everywhere** (the user's idea): maps, battles, menus. 4x is out, and with it the second setting. "2x anti-aliasing" (render.msaa) is
  the one setting. The depth buffer is half as large: 4 MB of video memory free, where two 1 MB off-screen buffers did not fit before.
- **Off by itself while the GPU is behind** (msaa_has_room): from two slow frames close together on (the half-size glow layer's rule: over 36
  ms, and drawn over 30 ms after the flip), until 150 frames in a row (5 s) were not. Slow again within 300 frames of coming back: twice as
  long, up to a minute. The glow layer works as in test 364 then; its shape for 2x is out.
  - The switch no longer waits for the GPU to finish, and programs are made for both kinds at once, so that it costs no frame.
- **Checked on the PC**: half_glow_test.sh with 2x (the slow frames turn it off) and without: at most 0.73 of 255 apart, 0 misuses of GXM.
  msaa_has_room on made-up frame times: stays on through single slow frames; a load that is slow only with 2x gets it 13 frames in 6,000.
- **The measurement, fixed before the test**: the map for a minute, Replays 17 and 23 once each. 2x stays on by default if the seconds under 28
  fps come to at most 8 in Replay 17 (5 without) and 14 in Replay 23 (11 without), and "to drawn" on the map stays under 25 ms.

## Test 366 (2x multisampling in battles; the glow layer's weights back)

Made on test 365. Not a regeneration.

- **Test 365's log** (5b35bd0a; Replays 23 and 17, once each; the user: "almost", and the camera was very close in Replay 17's last Holy, so
  that end is heavier than in test 364's log).
  - **The music's reads**: fixed. sceIoReadAsync is gone from [hle-time] in the fights but for one line (0.27 ms). Seconds with a frame over 50
    ms: Replay 17 19 of 146 (39 of 119), Replay 23 12 of 81 (18 of 70). The sound ran dry only while a replay loads, as before.
  - **The layer's new weights: missed.** "To drawn" at the end 69.6 ms in Replay 23 and 44.6 in Replay 17 (at most 40 wanted; 47.0 and
    43.9 before). The layer took 19 of 23.5 screens of glow in Replay 23, and the slowest seconds are still 24.7-24.9 fps. Test 364's weights and
    thresholds are back, and the log line's screens are out.
  - **0x08894B64 by hand: missed.** 0.19 ms a frame over the two fights (at most 0.15 wanted; the same two in test 364's log: 0.24). It
    goes with the next regeneration.
- **2x multisampling in battles** (the user: to see how it is). Battles had none: their frames are split into several screen scenes, and each
  split stores and loads the depth of every sample. Now they get 2x; outside battles 4x as before.
  - Settings: "2x anti-aliasing in battles", on. It can be changed in a fight, from the next frame.
  - The half-size glow layer works with it: 2x keeps two depth samples a pixel, one above the other, so the layer is 480x544 there
    (480x272 without) and loads the screen's depth as it is. It saves half of the glow's pixels then, not three quarters.
  - Off-screen buffers' draws use programs without multisampling, as those buffers have none (before, they got the screen's).
- **Checked on the PC**: half_glow_test.sh, now with either kind: 2x at most 0.68 of 255 apart, without 0.73, 0 misuses of GXM.
- **The measurement, fixed before the test**: how it looks is the user's call. For the speed, Replays 17 and 23 once each: it stays on as the
  default if the seconds under 28 fps come to at most 14 in Replay 17 (10 of 146 in test 365) and 16 in Replay 23 (12 of 81).

## Test 365 (Terra's Holy: the glow layer, the music's reads, the stage's view test)

Made on test 364. A REGENERATION.

- **Test 364's log** (29a550d0; the map, Replays 20, 17 and 23, once each). Rule met, **the vector code stays**: Replay 17's game thread
  28.7 ms a frame (at most 29.7 wanted, 30.7 before), Replay 23's 30.3 (at most 31.7, 31.7 before). 5-second windows over 33 ms:
  Replay 17 2 of 29 (9 of 28 before), Replay 23 3 of 15 (5 of 16). The map 30.1 ms, none over 33.
- **What is left** (the user: slow when Terra does Holy). In Replay 17 it is two things in a row:
  - 250-251 s, 24-26 fps: the game thread, 39-40 ms.
  - 255-258 s, 23-24 fps: the GPU ("to drawn" 43.9 ms), Holy's five orbs right in front of the camera, their glow
    over the whole screen. Replay 23 ends the same way (45.7-47.0 ms). In tests 352 and 356's profiles that effect paints 14-18 million pixels, 28-32
    ms of a 50-60 ms frame.
- **The glow layer took only part of it**: 1.3-1.8 layers a frame, nearly all ended early. Replay 17's draw log (test 323) shows why: among
  the effect's own sprites are two that subtract, which the layer can't hold (it has no negative colours). Each ends it, and what came after was often judged too
  little for another: the weight was half the box around a draw, so a mesh folded over itself several times counted once.
  - gxm_renderer.cpp, layer_weight: the triangles' own areas on the screen, overlapping ones each time (eight of a mesh's stand for
    all). With that the least worth a layer is 220 (64ths of a screen; 330 before) and 400 where the screen's scene must be split (600);
    a run taken last frame stays in down to three quarters of it.
  - The log's "half-size glow" line says how many screens of glow a frame has and how many the layer took.
  - half_glow_test: subtracting sprites among the glow, and every frame drawn twice (the layer goes by the frame before): at most 0.92 of
    255 apart.
- **The music's reads stopped the game**: about two sceIoReadAsync calls of 24 KiB every 5 seconds in a fight, each done in place with every guest
  thread held, 10-55 ms each (0.19-0.78 ms a frame on average; about 109 ms of the 5 seconds with Holy). In Replay 17 39 of 119 seconds have a frame over
  50 ms. hle_io.cpp: an asynchronous read of the disc now always goes to the reading thread, whatever its size, as those over 64 KB did.
- **0x08894B64 by hand** (d012_native_visible.hpp): which stage parts are in view, five planes against each part's box; 0.33 ms a frame
  in fights, 0.85 around Holy. All planes at once instead of one by one through the VFPU's registers. visible_test: 2.2 million boxes on x86
  and 0.4 million on ARM (qemu) against the generated code, 0 different.
- **The measurement, fixed before the test**: Replays 17 and 23, once each, watched to the end.
  - The layer's new weights stay if "to drawn" in the slowest window at the end is at most 40 ms in both (43.9 and 47.0 in 364).
  - 0x08894B64 stays if its [hot] share comes to at most 0.15 ms a frame over the two fights (0.33).
  - The reads: sceIoReadAsync in [hle-time] near 0; seconds with a frame over 50 ms counted against 39 of 119 and 18 of 70. A fix, so it stays
    unless something breaks.

## Test 364 (the game's vector code: whole registers at once)

Made on test 363. A REGENERATION.

- **Test 363's log** (1cb084d2; Replay 20 sharp on, off, on, then Replays 20, 23 and 17):
  - The heaviest 5 seconds of the EX finish: 34.2 / 34.2 / 34.0 ms on the GPU (at most 36.5 wanted): **the glow layer stays**.
  - Plain edges are not faster: **sharp edges stay**; the depth copy, its shader and the "Sharp glow edges" setting are out.
  - The sky's median 10.35 ms (at most 9.2 wanted, 10.23 before): **the alpha test without discard is out**.
  - The layer went off and on inside heavy stretches (a picture drawn in under 22 ms ended the moment, but it was drawn that fast
    because of the layer), with 38-45 ms frames in between. Now a moment ends after 60 frames that opened no layer.
- **The other slow moments are the game thread, not the GPU** (the user: effects other than the EX Burst still slow things down).
  In the 12 slow 5-second windows game code takes 36.9 ms a frame (28.8 in ordinary ones), the list reader 17-27, drawing 20-32.
  What grows most is the effect engine, 3.0 to 5.4 ms (up to 9.4), and in it the particles' updating: 0x08950C58, a rotation
  matrix from three angles, 1.5 ms on average in the 13 windows with the most effects, 157 of its 193 instructions vector ones.
- **The cause**: the generated code did the PSP's vector unit (VFPU) lane by lane through arrays on the stack. A 3x3 product was
  112 instructions and two calls to memset (now 48 and none), a 16-byte load or store four words with an address each, a rotation two sines and two
  cosines (each angle is used twice), and many operations looked at the prefixes first, with the code for one behind.
- **The fix**, for all generated code, effects or not:
  - PortableKit/include/psprecomp/vfpu_quads.hpp (new): the products, transforms, sums, scalings, minima and copies on whole NEON registers,
    straight from the register file. The same multiplications and additions in the same order.
  - PortableKit/tools/vfpu_quads.py (new; regenerate.sh runs it after inline_leaves.py): rewrites 5,310 loads, 3,225 stores and about
    2,400 operations of the main program to those forms, and the battle's 326 loads and stores; about 2,100 products, transforms, dot
    products and scalings take them without a rewrite. Two rotations about one angle share its
    sine and cosine (newlib's sincosf: the same bits as its sinf and cosf for 38.5 million angles).
  - A prefix is always set right before its operation. The script follows every way one can go; where none can be set, the 2,085
    checks for one are gone. With all of it 0x08950C58 is 11.6 KB of Vita code instead of 34.7. Nine files of the battle overlay (data read as code) keep theirs.
  - The hand-written model drawer and 0x088DBE64 use the same forms.
- **Virtual functions** (the effect engine calls its operations through tables): 971 calls go straight to the function's entry in the
  table direct calls use (invoke_indirect), no longer through the runtime's general path.
- **Checked on the PC**:
  - tests/vfpu_quads_test.py (new): every operation with the registers the game uses, NEON (qemu) against the plain code, 885 in all, NaNs
    and infinities where no arithmetic is done: 0 different; two planted faults caught.
  - difftest, old generated code against new, the effect engine's 7 tasks on 17 captured battle and map frames: 0 different.
  - difftest, all 8,862 functions of the main program on random registers and a real memory snapshot: 7 differ when run on their own, and
    the same 7 differ between two builds of the old code (-O1 and -O2; the values are NaNs' bits where they were looked at).
  - The hand-written ones: the model drawer on captured models, the sprite lists (x86 and ARM): 0 different.
  - half_glow_test.sh with the layer's new rule: at most 0.52 of 255 apart. Every generated file passes VitaSDK's compiler.
- **The measurement, fixed before the test**: Replays 17, 23 and 20, once each, watched to the end. The change stays if Replay 17's game
  thread takes at most 29.7 ms a frame over its fight ([cores] lines; 30.8 and 30.7 in tests 362 and 363) and Replay 23's no more than
  31.7 (363). There is no setting: it is compiled in.

## Test 363 (half-size glow: characters stay out of it)

Made on test 362. Not a regeneration.

- **Test 362's log** (5dd264b0; Replay 20 on, off, on, on): the heaviest 5 seconds 37.6 / 41.5 / 38.7 / 37.4 ms a frame on the GPU:
  3.9, 2.8 and 4.1 under "off". The rule wanted 5, so it was missed. The lowest fps in the finish 24.6 / 18.1 / 25.5 / 24.1; the
  user: "Works", but the glow comes over the character. Kept on that, with this fix, and measured again.
- **The cause**: characters' see-through parts (hair, cloth: 183 blended draws that write depth, a scene of their own) went into the
  layer. Their depth went into the layer's own copy, which is dropped when the layer is laid down; the glow after them was
  tested against a screen without them. They were also drawn at half size (the rough edges in the pictures).
- **The fix** (gxm_renderer.cpp): a draw that writes depth never goes into the layer. In three logs' probes none of the glow the
  GPU makes vertices for writes any.
- **The depth way**: 362 chose the copy (28.5 ms against 30.1 in its test at start; 71.2 on the screen). Now the screen's own depth
  with 4 samples a pixel (edges at full resolution); both were right on the hardware (0 of 53,751 points wrong), so the check
  and the timing at start are gone. "Sharp glow edges" off (not saved) takes the copy, to compare: real glow has many
  thin triangles, which may cost more with 4 samples.
- **Which draws are worth a layer**: by the part of the screen they cover, not their number. 362 spent a layer on 183 tiny draws
  (2.8 ms for 0.02 million pixels) and left scenes of 13 million pixels in 73 draws on the screen.
- **When**: two slow frames close together start it. Three in a row never came at 36 ms, where frames alternate between 33 and 50.
- **Laying it down alone** (before something reads the screen; 3.6 ms with nothing else in the scene): without loading and storing
  the depth. The layer's picture is in video memory when 12 MiB are free, else main memory as before; the log says which.
- **The swirl** and anything else drawn from the screen's own picture stays at full size.
- **The alpha test without discard**: GPU-vertex draws that only add or blend by their alpha and write no depth give a failed pixel
  alpha 0, which leaves the screen as it was. Two of the EX sky's three layers are such draws. A few new shaders are compiled the
  first time they are needed (about half a second each, once).
- **The EX sky's layers cannot be merged** (from the disc): org97, org98 and org99 in general_archive/field/field.bin hold domes of
  1,200, 1,200 and 1,488 vertices, one inside another, not one mesh drawn three times as the plan had it.
- **Host test** (half_glow_test.sh): characters added; 362's fault put back fails it (28 of 255 apart, 57% of the picture's blocks
  wrong). Both ways: at most 0.7 apart, 0.3% of blocks. It covers draws whose vertices the CPU makes.
- **The measurement, fixed before the test**: Replay 20 three times with "Half-size glow" on and "Sharp glow edges" on, off, on; a GPU
  profile about 25 s into each. (1) The heaviest 5 seconds of both sharp runs at most 36.5 ms (5 under 362's "off" run): the glow
  layer passes its rule. (2) Sharp edges stay unless the run without them is at least 3 ms under both. (3) The sky (screen#1 with 4
  draws in the probe frames; 9.4-11.1 ms in 362's log): the discard change stays if its median is at most 9.2 ms.

## Test 362 (glow at half size, in one layer, for a whole screen scene)

Made on test 360 (361's trimming is out). Not a regeneration.

- **Why again** (the user): Replay 20's EX finish is held by one screen scene of 434-447 see-through draws, 17 million pixels, 36-37
  ms of its 58. Tests 260-269's layer gained nothing because it took only the added glows: alpha-blended draws between them
  had to go on the screen in order, so the layer was laid down up to 9 times a frame, and each time split a screen
  scene (about 2.5 ms). Its missing arcs were never explained. A likely cause, from the code, not proven: the
  screen's depth is stored only while depth-tested draws follow a split; with those in the layer, storing stopped,
  and the layer read old depth until a hit's own effects started it again. Draws into the new layer count as such draws.
- **gxm_renderer.cpp, the layer** (480x272): added, alpha-blended and fixed-factor draws, 3D ones and full-screen 2D flashes, all
  in the game's order. Its colour is what the draws add; its alpha is how much of the screen behind stays (each draw
  multiplies it by its destination factor). It is laid over the screen once, by the next screen scene's first draw, so
  no scene is split for it. Off-screen passes in between do not end it: the next run of draws goes on in the same layer.
  Not in it: the HUD (2D draws that do not cover the screen), subtracting and masked draws, draws under a scissor.
  Anything that reads the screen, a block transfer and the flip lay it down first.
- **Depth**: 4 samples a pixel at half size are as many as the screen's pixels, so the layer's scene loads the screen's
  stored depth as it is; edges against characters stay at full resolution. If that does not work on the hardware: a
  copy of the depth made by a full-screen pass (the read test 264 checked on the Vita).
- **At start** both ways are checked (known depths drawn, laid down and compared with the right picture) and timed (48
  full-screen glows, against the same on the screen); the faster right one is used, none if neither is. "[gxm] half-size
  glow" lines. With the copy, depth that see-through draws write is lost when the layer is laid down.
- **When**: after 3 frames in a row over 36 ms apart whose picture took over 30 ms from flip to drawn, until 30 in a row take
  under 22 ms. Which scenes: each part of the frame is judged by the same part of the last frame (40 fitting draws,
  or 200 where an open scene would have to be split). A wrong guess costs a split, never a wrong picture.
- **Difference to expect**: softer glow in those moments; where glow already saturates the screen and something dark is blended
  over it, the result is a little brighter (the screen clamps at white in between, the layer does not).
- **Setting** "Half-size glow" (on; not saved). Every 150 frames a "half-size glow" line: layers, draws in them, times laid down,
  what did not fit and why. The GPU profile names the scene "half-size layer".
- **Host test** gpu/tests/half_glow_test.sh (new): the renderer itself over a small software GXM, frames of random draws, the setting off
  against on. Both ways right, 52 random frames: at most 0.9 of 255 apart on average and 0.1% of 8x8 blocks over 8, no
  GXM call out of place; four planted faults of four caught (coverage, a read of the screen without the layer, vertices
  overwritten, a misfit drawn into it). Only draws whose vertices the CPU works out: it has no vertex programs.
- VitaSDK -O3: the renderer and the settings compile, no new warnings.
- **The measurement, fixed before the test**: Replay 20 three times, the setting on, off, on, a GPU profile (bottom right) started about
  25 s into the fight so its 40 s hold the EX finish. From each run's "[gpu] per frame" lines the heaviest 5 seconds (test
  361: 42.2 / 41.9 / 42.0 ms). Kept if both "on" runs are at least 5 ms under the "off" one and the user is fine with the look.

## Test 361 (3D glow quads cut to the part that adds something)

Made on test 360. Not a regeneration.

- **Why**: at its heaviest a frame of Replay 20's EX Burst is 58-60 ms on the GPU, 36-37 of it one screen scene of about 440 glow
  draws, 17 million pixels (test 356's profiles). trim_quad cuts 2D quads to the part of their texture that adds something;
  3D quads were always drawn whole.
- **PortableKit/host/gpu/glow_quad.hpp** (new): the outline (eight sides: a rectangle with its corners cut at 45 degrees) of
  a texture's texels that can change a pixel, widened by the filter's reach, and a flat quad cut to it in its own plane,
  before the transform, so perspective stays exact. For draws added by their alpha: texels whose alpha times brightest
  channel is under half a step of 255 (doubled when the draw doubles) count as nothing; for alpha blending: alpha 0.
- **gxm_renderer.cpp** (cut_glow, called by submit_draw): a blended textured draw on the screen that is one quad (strip or fan of
  4), unlit, without fog, bones or texture generation, is cut; its vertices are then worked out by the drawing thread
  (draw_prep.cpp prepare_polygon). Nothing left: not drawn. Over 95% left, bent, repeating, or with several colours:
  drawn whole by the GPU as before. A texture's outlines are worked out once, one texture a frame.
- **Setting** "Cut 3D glow quads" (on; not saved). A "[cut]" line with the per-frame lines: how many a frame were cut, the part of
  their area kept, and why the others weren't.
- **Host test** gpu/tests/glow_quad_test.sh: 60,000 random textures and quads in perspective, whole against cut, pixel by pixel:
  0 failures (nothing left out that adds half a step, what is kept samples the same place); six planted faults caught.
- VitaSDK -O3: the renderer, draw_prep and the settings compile, no new warnings.
- **The measurement, fixed before the test**: Replay 20 three times, the setting on, off, on, a GPU profile (bottom right) started about 25 s
  into the fight so its 40 s hold the EX finish. From each run's "[gpu] per frame" lines the heaviest 5 seconds (test 356: 41.8 /
  41.9 / 42.0 ms). Kept if both "on" runs are at least 1 ms under the "off" one and the picture is the same.
- **Result (log 34645f75)**: out by its rule. The heaviest 5 seconds of Replay 20's EX finish, on / off / on: 42.2 / 41.9 / 42.0 ms on the
  GPU. In the finish it cut nothing: 220-300 draws a frame are not one quad (meshes, or several quads in one draw) and about
  100 are quads its state test refused. In ordinary fighting 3-11 quads a frame were cut, to 86% of their area, the
  least an eight-sided outline of a round glow leaves. Letting the refused quads in would at best take 14% off about a
  quarter of the glow draws. Taken out of the tree; goes out with the next build.

## Test 360 (the list reader's loop)

Made on test 359, with its step 3 (bones as one block) taken out. A REGENERATION.

- **The user: any way to make the list reader faster, and was the bypass wrong?** Whole captured frames (map, Replay 17:
  their complete display lists) run through the real reader on the PC (callgrind): 4.0 million instructions a map frame
  for 51 thousand words; about 26 a word went into the loop itself before the word did anything, and 26 a state
  command into entering and leaving handle_command. Few cache misses (5 thousand a frame, 32 KiB cache), so it is
  instructions. Of 14,459 state commands a frame, 9,521 write the value their register already holds (Replay 17: 8,886
  of 13,260). Step 3 of the packets has no fault that the tests can find; why it saved so much less on the Vita than
  counted on the PC is not known.
- **ge_state.cpp, execute_list**:
  - A word that writes the value already held is left out (kClassRepeats, held_): only commands that set state from
    their data alone and whose state nothing else sets; not addresses, matrices, the address halves, or commands
    that act.
  - Words are read from a whole region (RAM, video memory, a packet's list) looked up when the pc leaves it,
    not page by page; the loop's variables stay in registers.
  - What a waiting merged draw must go before is one bit in the command table instead of up to nine compares.
  - A packed bone matrix is unpacked four values at a time and copied at once.
  - The vertex size is kept for the vertex type instead of worked out for every draw; block transfers are out of
    handle_command's body.
- PC, instructions a frame: the map 3.98 -> 2.88 million (-28%), Replay 17 5.17 -> 4.04 (-22%).
- **Host tests**: tests/reader_frame_test.sh (new): 17 captured frames, three times over each, through test 358's reader
  and this one: every draw the same in every byte (state, bones, indices, versions, vertices' place); five planted
  faults of five caught. packet_test (4 of 4 faults) and matrix_bypass_test (19 of 19) pass.
- VitaSDK -O3: ge_state.cpp compiles, no new warnings.
- **The measurement, fixed before the test**: no switch (the old loop is gone), so against tests 358 and 359 on the same spot
  of the world map, "Model packets" on, a minute, the [cores] medians after the first 10 s. The reader was
  28.3 / 28.5 (358). Kept if it is under 27.4 ms and the picture is the same.
- **Result (log fac65a94)**, the world map 98-178 s: the reader 24.55 ms (median), the game thread 33.0, drawing 25.25,
  median fps 29.9. Under 27.4: kept on the timing (the picture: the user's to say). With packets on it is now about where it
  was with them off (23.0-23.5). Replay 19 against test 359's log, matched 5-second lines by eye: about 3-4 ms less.

## Test 359 (model packets, step 3: a mesh's bones as one block)

Made on test 358. A REGENERATION (d012_native_draw*.hpp and d012_model_packet.hpp changed).

- **Test 358's log (2597ab95), the world map, packets on / off / on** (56-117 s, 129-228 s, 239-340 s; medians of
  the [cores] lines after the first 10 s): game thread 33.0 / 33.9 / 33.0 ms, list reader 28.3 / 23.5 / 28.5, drawing
  27.5 / 27.7 / 27.1; median fps 29.6 / 28.9 / 29.4. No model left out. **Packets stay** by the rule (the
  user: nothing broken in the picture). The reader pays 4.9 ms for the game thread's 0.9.
- **The change**: in a packet's list a mesh's bones are one block (GeState::kPaletteTag, 0xA9: up to 8 matrices,
  copied into the reader's bone matrices at once) instead of a BOFS, BASE, CALL, run and RET each; the part's bones
  are worked out once, without sub-lists (DrawT::bones, the expansion only). On the map models upload about 1,400
  matrices a frame. The game thread's side is unchanged.
- PC (callgrind, the map state, 40 models, instructions): reading the game's words 5.7 million; the packet, its
  expansion included, about 8.2 in test 358 (words plus expansion) and 6.6 now: what packets add to the reader
  is down by about two thirds.
- **Host test** (packet_test.sh; versions now compared by where they move between draws, since a block moves them
  once): 1,483 models, 0 different; eight planted faults of eight caught. matrix_bypass_test passes (19 of 19).
- VitaSDK -O3: unit 0108 and ge_state.cpp compile.
- **The measurement, fixed before the test**: as test 358's: the world map, "Model packets" on, off, on, a minute
  each, the [cores] medians after the first 10 s of each. Step 3 stays if the list reader's cost of packets (on less
  off) is under test 358's 4.9 ms in both "on" minutes and the picture is the same; packets themselves stay if the
  game thread is again lower in both.
- **Result (log 6df66481)**, the world map, on / off / on (59-104 s, 134-169 s, 187-226 s): game thread 32.5 / 33.2 / 32.15
  ms, list reader 27.2 / 23.0 / 27.95, median fps 30.0 / 28.9 / 29.9. **Packets stay** (the game thread lower in both).
  **Step 3 out** by its rule: packets cost the reader 4.2 and 4.95 ms, not under 4.9 in both. The block was in use
  (matrix blocks 730 a frame against 1,717). The PC estimate (1.5-2 ms left) was wrong: it counted instructions; the
  likelier cost on the Vita is the walk through model data not in that core's cache (not measured). Taken out of
  the tree; goes out with the next build.

## Test 358 (model packets, step 2: the game thread writes only the packet)

Made on test 357. A REGENERATION.

- **Test 357's log (e2f925fd)**: 397,311 models compared on the Vita, 0 different, 0 not comparable, 0 malformed
  (the world map 498-1799 s, Replay 23). The fps drop on the map was the check: list reader 34.6 ms a frame with
  it on, about 23 with it off (median fps 27.0 / 28.6; the run with it off only 49 s).
- **The change**: the packet now stands in place of the model's words (DrawT::draw); the list reader works the
  words out into a window outside guest memory (0x0E000000, 1 MiB) and runs them there (ge_state.cpp
  execute_list, called for the packet's list), then goes on after the packet. The comparison is gone from the
  build. A model whose draw hook would run, or a list with too little room, still gets the game's words.
- **Cheaper expansion** (PC, callgrind, instructions, the same models): the walk itself 0.73 / 0.89 million (map /
  battle state), writing the packet 0.19 / 0.23, the expansion 1.58 / 1.94: 2.2 times the walk, where test 357's was
  about 5. The walk's own memory is reached without a search, a filter sends most reads straight to guest
  memory, the stack is no longer cleared for each model.
- **Fixed on the way**: a chosen-part list (on the caller's stack) is now copied into the packet; the small list
  a null material calls is made by the game thread.
- **Host test** (tests/packet_test.sh, rewritten): the game's words and the packet both through the real GE
  reader, every draw compared (state, matrices, bones, indices, versions, vertices' place), whole and in
  pieces, everything the game changes scribbled over first. Map, Replay 17 and battle states: 1,483 models,
  0 different; five planted faults of five caught. It found a matrix block crossing a 4 KiB page in the
  window being read from guest memory (the model cut short): fixed. matrix_bypass_test: passes, 19 of 19 faults.
  The drawer without packets against test 356's: 44 states, 0 different.
- VitaSDK -O3: unit 0108, ge_state.cpp, d012_camera.cpp compile, no new warnings.
- **The measurement, fixed before the test**: the world map, standing still in one spot, "Model packets" (Engine
  settings) on, off, on, a minute each. From the [cores] lines, leaving out the first 10 s after each switch:
  packets stay if the game thread's median is lower in both "on" minutes than in the "off" one, the list
  reader's median stays under 33 ms, and the picture is the same. Otherwise they come out.

## Test 357 (model packets, step 1: the check)

Made on test 356. A REGENERATION (the model drawer's native changed).

- **Test 356's "clears as scene starts" taken out** (its result is under Test 356): folded_clear_depth, the
  scene start depth, the setting and its host test are gone.
- **vita/PLAN.md phase 1c, model packets** (the user: 1c, then 1b). On the PC (callgrind, real models from a
  captured battle) the hand-written drawer spends about 75-80% of a big model's instructions walking parts and
  primitives and writing their state, about 17% on bone matrices; on the map its whole subtree is 1.87 ms of the
  game thread's 33.8 ms (test 352). The aim of step 2 is about 1.5 ms off the map's game thread; this build
  only checks that the list reader can make the same words.
- **vita/natives/d012_native_draw*.hpp**: the walk is one source, `DrawT<Mem>`, templated on where it reads
  and writes; `Draw` (GuestMem) is the game thread's, as before. PC check: 60 entry states (draw_states.sh,
  real models, random flags, chosen parts, short room) against test 356's drawer: 0 different.
- **vita/natives/d012_model_packet.hpp** (new): in DrawT::draw, before the parts, the game thread writes a
  packet at the list's write pointer (a NOP tagged 0xA8, the drawer's arguments, where the words start and
  their room, and copies of what the walk reads that the game changes from frame to frame: the model's block
  +0..+207, each drawn part's record +0..+47 and its matrix at +128, the matrices of the parts its bones name,
  its morph weights, the module's draw hook and environment block at 0x09AF71A0). The game's words follow as
  before; the packet's third word gets their length once they are written. None for a model whose draw hook
  would run, or with under 16 KiB of room left after it.
- **PortableKit/host/gpu/ge_state.cpp**: a NOP tagged 0xA8 is a packet: the reader waits until it is all
  written, calls the port's d012_model_packet (a weak reference: without one the packet is skipped) and
  carries on after it.
- **The reader's side** (d012_model_packet): it runs the same walk on the packet (the copies read from it, a
  stack of its own, the words into a buffer standing in for the list at the list's own addresses) and compares
  them with the game's words, word for word; then the game's words are read as before. Nothing drawn changes.
  A "[packets]" line every 4,096 models: compared, different, not comparable (the words ran out of room), cut
  short (the walk wrote outside the list and its stack), malformed; the first eight differences with the
  model, the flags and the words around the first different one.
- **Engine settings > "Model packets: check"** (on; not saved): off, no packets.
- **Host test** vita/natives/tests/packet_test.sh STATE: real models from a captured state, random flags,
  chosen parts and room; the drawer runs with packets on, then every byte the packet copied is scribbled over
  in memory (as the next frame would change it) and the packet is expanded and compared. Two battle states,
  the map, Replay 17 (18, 19 and 99 models): 1,960 packets, all the same, 0 failures; planted faults: the
  copies left out caught every time (where any part was drawn), the matrices in the copies changed caught
  whenever the words hold a matrix.
- VitaSDK -O3: the hooked unit 0108, ge_state.cpp and d012_camera.cpp compile (no new warnings).
- **The cost**: this build is for correctness: the game thread copies each model's packet (a few KiB) and the
  list reader walks every model a second time, so frame rates can be a little lower with the setting on.
- **The user: the fps drops on the map.** Measured on the PC only after sending it (callgrind, 58 models, the map
  state / a battle state), instructions: the drawer's walk 1.27 / 1.48 million, writing the packets 0.41 / 0.39,
  the reader's expansion 8.2 / 8.7 (about 6 times the walk: every read searches the copies, and 32 KiB of stack
  is cleared for each model). The likely cause, not confirmed by a log yet.
- **Test**: the world map for a minute and a fight (any replay), with the setting on; the log's "[packets]"
  lines. Step 2 (the game thread writing only the packet) is made when they show 0 different; a difference
  names what the packet is missing.

## Test 356 (clears as scene starts)

Made on test 355. Not a regeneration.

- **The change** (gxm_renderer.cpp folded_clear_depth, emit_draw, begin_scene): a whole-screen clear of depth
  alone (no colour, no alpha) to depth 0 or 65535, made of through-mode sprites laid side by side in columns or
  rows that cover the screen, which is a screen scene's first draw: the scene starts from that depth (GXM's
  background depth) and loads none, and the clear draws nothing. A second such clear to the same depth before
  anything is drawn is dropped too. Only 0 and 65535, because those are exactly 0.0 and 1.0 both ways; a
  whole-screen depth clear to any other depth is drawn and logged once ("to neither the nearest nor the
  farthest depth"). A scene that does not start with such a clear starts as before.
- What it aims to save: each later screen scene's depth read (8 MiB of 4x depth) and the clear's 0.52 million
  pixels; test 353 counted 3 whole-screen clears a frame in fights, 2 of them depth only, 1-2 first in their
  scene. GPU time only: the map, held back by the game thread, gains nothing.
- **Its check**: the per-frame log counts "clears as scene starts"; the setting "Clears as scene starts" (on;
  not saved) turns it off for comparison and for a picture check. Host test tests/clear_fold_test.sh: 1,210
  planted clears (strip counts 1-32, columns and rows; gaps, missing and short strips, other depths, colour or
  alpha writes, short scissors, triangles), 0 failures; five planted faults in the function all caught.
- **Test** (the rule, fixed now): Replay 20 three times, the setting on, off, on (SELECT page before each
  fight), a GPU profile (bottom-right corner) at the same moment each time, as the fight starts. Kept if the
  picture is the same as with it off (nothing missing or drawn through, the EX Burst included) and the GPU's
  busy time a frame over each 40 seconds is lower in both runs with it on than in the run with it off; taken
  out if the picture differs or either run with it on is busier.
- **Result (log 93bcda85)**: taken out by the rule. GPU busy a frame over each profile, on / off / on: Replay 20
  31.15 / 31.08 / 31.47 ms; Replay 23 (two profiles a run) 24.68, 26.44 / 24.80, 26.58 / 24.92, 26.87 ms. The fold
  hardly happened: 0.0 clears a frame in 166 of 170 reports, 0.1-0.2 in the rest. No clear to any other depth was
  logged, so the fights' depth-only clears are to 0 or 65535 but come after other draws in their scene (the
  probe frames show them drawn in screen scene 5 and 3, behind other draws); a clear in the middle of a scene
  cannot become its start. Removed from the tree (goes out with the next build): folded_clear_depth, the scene
  start depth, the setting, the host test.
  Also seen: about 1 probe frame in 12 has an empty screen scene (0 draws, its depth loaded and stored, 1.9-3.0
  ms); small on average (about 0.2 ms a frame).

## Test 355 (the blind mark kept: test 354's fix did not hold)

Made on test 354. Not a regeneration.

- **Test 354's log (0e3da086)**: Replay 20 three times in one install (78-317 s), the menu, the world map
  (340-677 s).
  - **The fix did not hold**: the menu's 512x32 texture at 0x096DFBF0 was marked eleven times, every 1.07 s,
    that is every 32 frames. Every 32 frames the renderer frees textures idle for 300 frames and with them threw
    away everything it knew about every texture, the mark included. Each texture was marked again at its own
    frame in 32 and hashed in full from then until the next pass, so the background was drawn fresh for part of
    every 32 frames (it was seen moving in 354) and could stand still for up to 31. The EX
    Burst texture 0x095CD140 was caught in the first and second plays (the log's 16 lines ran out before the
    third). Also caught: 0x08E33480 (256x256 format 5), 0x0992C4B0 and 0x0992E230 (512x32 CLUT4).
  - That same clearing hashed every texture in full twice in 32 frames instead of once (the map: 7.3 full hashes
    a frame with 119 textures, 119 / 32 x 2 = 7.4), and a texture whose own frame in 32 fell on the clearing
    frame could never be marked.
  - **The EX Burst on the GPU**: three plays, the same each time (136-139 s, 209-212 s, 298-301 s): 50-61 ms a
    frame on the GPU for about 2 seconds, 17-19 fps. Screen scene 4 takes 27-36 ms of it: 390-460 blended
    textured draws covering 12.7 million pixels (2.1 ns a pixel), the largest three 128x128 quads with 1.6
    million. The rest of the replays: GPU busy 26-34 ms a frame.
  - **The world map**: median 29.5 fps (mean 29.4), the game thread 33.2 ms a frame (median); drawing 28-30 ms on
    its core, the list reader 23-25 ms. The low seconds (26-28 fps) are the game thread at 36-38 ms, not the
    renderer. The map is held back by the game thread.
- **The change** (gxm_renderer.cpp evict): what each texture state turned out to be is kept across the 32-frame
  pass; only entries whose texture is freed go. The blind mark now stays until its texture has been unused for
  300 frames (10 seconds). Full hashes: once in 32 frames per texture (half), and marked textures every time.
- **Test**: Replay 20; does the EX Burst background move (at most a second's pause at its start)? The log should
  name each texture once, and "full hashes" on the map should be near 3.7 a frame.
- **Result (log 1639fc59)**: Replay 20 twice in one install (59-231 s), the world map (242-689 s). Each texture is
  named once while it stays in use (the EX Burst texture once a play: it is forgotten after 10 seconds unused).
  Full hashes a frame: the map 7.2 -> 3.8, the replays 2.6 -> 1.6; their time on the drawing core 0.25 -> 0.14 ms
  (the map). The map otherwise as in 354: median 29.5 fps, the game thread 33.2 ms a frame, drawing 28.2 ms. The
  EX Burst still drops to 17-20 fps for about 2 seconds (116-117 s, 211-212 s).
  The user: the EX Burst background moved in both plays.

## Test 354 (the EX Burst background: a texture the sampled hash misses, hashed in full)

Made on test 353. Not a regeneration.

- **Test 353's log (aba3c8cb)**:
  - **The stale check found the EX Burst background**: in Replay 20's EX finish a 512x512 texture at 0x095CD140
    (format 1, 5551) changed every frame while its sampled hash (192 words spread over its 512 KiB) stayed the
    same. Outside a check the renderer hashes such a texture in full only one frame in 32, so the background
    moves about once a second and looks stopped; whether the game's changes land on the sampled words depends on
    what it draws into it, so it comes and goes. The check drew it fresh, which is why it did not show this time.
    Also caught: the menu's 512x32 CLUT4 texture at 0x096DFBF0 (stale up to 31 frames at a time), one resident
    vertex block (96 bytes, dropped from video memory at its next check as always).
  - **The fps drop on the world map after the replays**: the check itself. A white flash at 820.8 s started one
    just before the map loaded (829.9 s); for its 450 frames every texture was hashed in full (58 full hashes a
    frame against 5 after), fps 18-25 until it ended at 838.8 s, 29-30 from 840 s. "Opaque by texels" made 1.4
    draws a frame opaque there.
  - **Opaque by texels**, Replay 17 on / off / on: median fps 30.0 / 29.9 / 30.0 (means 28.70 / 28.61 / 28.74);
    28-30 draws a frame made opaque. Kept by the rule as written; the frame cap makes the frame rate a blunt
    measure, so later GPU changes are measured by the GPU profile's times instead.
  - **The screen's clears** in fights: 3 a frame, all whole-screen: 1 colour and depth, 2 depth only; 1 to 2 are
    the first draw of their scene; 1.57 million pixels a frame (about a fifth of the screen's). Next: a depth-only
    clear that starts a screen scene can be GXM's background depth instead (no pixels drawn).
- **The fix** (gxm_renderer.cpp texture_for): a texture whose full hash once differs while its sampled hash
  does not is marked and hashed in full every time it is used from then on. The first change still waits for
  its frame in 32 (up to about a second), then it follows every frame. The log names each such texture once
  ("changed where its sample does not look"). The stale check and the clears line are taken out.
- **Test**: Replay 20 a few times, the first right after starting the game: does the EX Burst background move
  (at most a second's pause at its start)? The world map for a minute.

## Test 353 (opaque by texels; the stale check; the screen's clears)

Made on test 352. Not a regeneration.

- **Test 352's log (08688d17)**: no crashes. CPU profile on the world map: 35.7 ms a frame, game code 33.8 ms;
  the model drawer and the graphics library about 5.3 ms of it. GPU profile: Replay 20 median 30.4 and 32.5 ms
  (up to 67 in its EX finish), Replay 17 31.2 (up to 58), Replay 23 28.6 (up to 48); the screen's scenes 85-88%,
  7.4-8.6 million pixels a frame at about 3.4 ns a pixel. Details in vita/PLAN.md. The EX Burst background stood
  still in Replay 20's first play again (the user).
- **vita/PLAN.md and vita/TRIED.md** replace vita/natives/PLAN_CORES.md: the plan from here (the renderer
  first), and one line for each thing tried and how it came out.
- **Opaque by texels** (gxm_renderer.cpp footprint_opaque, the setting "Opaque by texels", on at every start): a
  2D draw is drawn opaque when every texel it can sample is opaque, not only when its whole texture is. Aimed at
  the HUD's gauge masks (CLUT8 128x128, alpha-tested, 0.8-1.3 million pixels a frame in test 352). Written in
  test 323 and held until the renderer was handed over. Host test PortableKit/host/gpu/tests/footprint_test.sh:
  4,200 planted cases, and five planted faults each caught (one, a quad reaching the texture's right edge, added
  now). The [gxm] "per frame" line gives how many draws a frame it made opaque ("opaque by their texels").
- **The stale check**: from a white full-screen flash (the EX Burst's), for 450 frames (about 15 s), every texture
  is hashed in full and every resident vertex block re-read at each use, and each one the usual shortcuts would
  have shown from before it changed is logged ([stale-check] lines, the first 24, then a count). During the check
  those are drawn fresh, so if the background moves for those 15 s in a first play, that is the cause too.
- **The screen's clears**: a [gxm] line every 150 frames: how many clears a frame, what they clear (colour,
  depth, depth only), how many cover the whole screen and how many are the first draw of their scene, and their
  pixels.
- **Test**: Replay 20 first (its EX finish: does the background move; the [stale-check] lines). Then Replay 17
  three times: "Opaque by texels" on, off (Settings page), on. **Rule, set now**: kept if both "on" plays' median
  [perf] fps over the fight is above the "off" play's.

## Test 352 (0x088CBDFC's check off)

Made on test 351.

- **Test 351's log (dbdc5c2a)**: [slots-check] 69,615 calls compared over the world map and Replay 23, **0
  different**. No crashes; hitches only at loads. With the check on (each call made twice): the world map's busy
  stretch guest 32.9, list reader 22.8, drawing 22.6 ms a frame (medians); Replay 23's fight 31.5 / 19.5 / 19.4.
- vita/natives/d012_native_slots.hpp: D012_SLOTS_CHECK now 0 by default. 0x088CBDFC runs hand-written only.
- What it should save: on the PC 4.6-7.5% of 0x08A64400's instructions, which is about half a percent of the
  map's frame: inside how much plays of the same scene move, so not measured on/off.
- A REGENERATION.

## Test 351 (0x088CBDFC by hand, with its check)

Made on test 350.

- **Test 350's log (6e857db3)**: Replay 17 list reader 22.9 / game 29.1 / drawing 20.5 ms a frame; Replay 23
  19.5 / 33.8 / 21.3; the world map 23.3 / 34.0 / 22.2. No crashes; hitches only at loads.
- **vita/natives/d012_native_slots.hpp: 0x088CBDFC by hand** (the battle overlay's 0x08A64400 calls it: a search
  over an object's slot table, 12 single slots and 6 groups of 3), with the two lookups it calls in its loops
  (0x088B7A88, 0x088B7AB8) folded in. Hooked by apply_hot_natives.py; "Hand-written functions" turns it off.
- Checked on the PC (difftest): 1,000 random states and four captured world-map states of 0x08A64400 (test 297),
  0 different. 0x08A64400's instructions on those four (callgrind): 141,526 -> 134,946, 113,772 -> 107,192,
  142,934 -> 136,354, 87,880 -> 81,300 (4.6-7.5%). 0x08A64400 is about a tenth of the map's frame.
- **Its check is on** (D012_SLOTS_CHECK): every call runs both ways, the generated code's result is kept, and v0
  and every word the native wrote are compared. The log gets a [slots-check] line every 4,096 calls ("N calls:
  N compared, N different") and a line for each of the first five differences. With the check on, the call
  costs more than before; the gain shows once the check is off (next test, if it shows 0 different).
- Tried and not shipped (PLAN_CORES items 11 and 12): register summaries at calls in the generated code (0.0 to
  +0.2% with the hand-written functions on); 0x089B2974 by hand again (no faster, as in test 279); 14 more of the
  overlay's functions by hand (all 0 different, but 1.8-3.5% more instructions together: they keep the guest
  registers in the context, and the generated code's locals are cheaper). PortableKit is test 350's.
- Test: the world map and a fight, like test 350; send the log. Look for [slots-check] lines.
- A REGENERATION.

## Test 350 (the library world matrices out; the list reader's commands cheaper)

Made on test 349.

- **Test 349's log (4389a1b3)**, the rule as written: **Replay 17 list reader on 25.1, off 22.8, on 25.5 ms a
  frame: fails, the world blocks come out.** Replay 23 19.7 / 19.3 / 20.7; the world map (off then on, one pair)
  24.2 / 23.8. The matrix words read as commands went from about 1,400-1,800 a frame to 0, about 4% of the
  words, with no gain the reader shows. The first Replay 17 "on" play had a sleep in its window (693 s); the
  third had none and was higher than "off" too.
- The heap over 1,230 s with four sleeps: the renderer's caches level off (19 program variants, 72 fragment
  programs, 24 KiB in the shader patcher, 6 offscreen buffers, 12 render textures from 740 s on); the C heap
  117 -> 123 MiB at Replay 23's start, then 123-126 to the end, 128 in the last line. No growth from the sleeps.
  The "[gxm] kept:" line and the patcher's counting came out again (gxm_renderer.cpp is test 348's).
- Out: vita/natives/d012_native_upload.hpp, its hook (apply_hot_natives.py), its include, the "Bypass: library
  world matrices" setting (d012_camera.cpp) and the test's upload side; the model drawer writes the library's
  uploads as commands itself again (d012_native_draw.hpp, as in test 348). The bone runs stay.
- **Where the reader's instructions go** (vita/natives/tests/reader_bench.cpp: a captured frame's list through
  GeState on a PC, its draws handed over as ge_pipe_draw does; three Replay 23 frames captured in test 328, the
  material sub-lists the game keeps in VRAM answered with a RET since VRAM isn't captured; callgrind): the
  command loop 34%, handle_command 26%, a draw's handing over 17% (state pieces compared and copied), vertices
  about 9%, matrix blocks 4%.
- **PortableKit/host/gpu/ge_state.cpp**: handle_command looks up what a command does to the state and program
  versions in a 256-entry table made at compile time, instead of testing it range by range; the
  TRACE_MATERIAL/TRACE_LIGHTING checks behind one flag read once; the view matrix's source set in its own case
  instead of a test on every word; ignored commands counted in an array instead of a std::map (hundreds a frame).
  The same versions and state for every command, by construction.
- Checked: reader_bench's digest of every draw (state bytes, versions, vertices, indices, raw vertices, bones)
  identical before and after on all three frames; the reader's instructions per frame 6-8% fewer (callgrind,
  without the bench's own sink: handle_command -15%, the loop -9%). matrix_bypass_test: passed, planted faults
  19 of 19. VitaSDK -O3 -Wall -Wextra: ge_state.cpp compiles (one old warning, an unused parameter).
- On the Vita that is about 1 ms of the reader's 20-26 ms in a fight if it scales: inside the 1-2 ms the
  medians move between plays of the same replay, so not measured on/off.
- A REGENERATION.

## Test 349 (the display-list bypass, step 3: the library's world matrices as blocks; the heap's contents)

Made on test 348.

- **Test 348's log (3195972e)**, the rule as written (each play from the first [cores] line with the list
  reader at 10 ms or more, that line and the next 12, the median): **Replay 17 on 23.8, off 26.2, on 25.9 ms
  a frame: both "on" lower, the bone runs stay.** Replay 23 the same way: 20.0 / 21.0 / 20.2. Drawing (the
  render core) Replay 17 20.3 / 23.1 / 21.8. Game code unchanged (29.0 / 29.1 / 29.4; core 0's cycles a frame
  11.98 / 11.96 / 11.82 M: the medians' spread is the lines' noise, 14-40 ms each). Matrix words still read as
  commands: about 5,000-8,700 a frame with runs off, 350-3,500 on. No stall; [hitch] lines only at loads.
- The extra memory after each battle: 8,208 / 8,208 / 8,192 KiB (8,192 of it the two effect pools' joined
  blocks); the sweep gave back 416-492 KiB a battle. No leak. The C heap (the port's own) 119 -> 126 MiB in use
  over 1,150 s, rising with new content (Replay 17's start, Quest24's) and flat across the three Replay 17
  plays; whether it levels off over a long session and sleeps isn't known yet.
- Where the remaining matrix words come from: the reader counts WORLD (0x3B) and BONE (0x2B) data words; in
  the main program the only code left that writes them as commands is 0x089A1508's world case (25 call sites
  through 0x089A04F4 and directly); the battle overlay writes neither and doesn't call it directly.
- **vita/natives/d012_native_upload.hpp**: 0x089A1508 by hand (registered in apply_hot_natives.py; a leaf). The
  four kinds' words as the game's, and the registers it leaves (v0, v1, a3, t0-t3). A world matrix goes as the
  matrix bypass's world block (marker with number 0, then the 12 floats: same size, same place), unless
  Engine settings > "Bypass: library world matrices" is off (d012_camera.cpp; "[bypass] library world
  matrices on/off" in the log). The hand-written model drawer uploads through it too.
- **PortableKit/host/gpu/gxm_renderer.cpp**: a "[gxm] kept:" line every 150 frames: program variants, fragment
  programs, the shader patcher's host memory (counted in its allocator), texture look-ups, the decode buffer,
  offscreen buffers, render textures. Resume touches none of it (the system event handler only sets the clocks
  again).
- **vita/natives/tests/matrix_bypass_test**: an upload side: 100,000 cases (kinds 0-3, others, -1; aligned and
  not; switch on and off) against the game's result written out from the instructions: words, v0, v1, a3,
  t0-t3. Passed. Planted faults: 24 of 24 caught (5 new for the upload). difftest against the generated code
  with the switches off: 0x089A1508 3,000 states (chain) and 1,000 (no-chain), 0x089A04F4 and 0x089A2568
  1,000 each, 0x089B46F8 on real models 8 states: 0 different. VitaSDK -O3: d012_camera.cpp, units 0103 and
  0108 compile, no new warnings.
- The measurement, fixed before the test: play Replay 17 three times in one battle session ("watch again"), "Bypass: bone runs" on throughout: the first with Engine settings > "Bypass: library world matrices" on, the second off, the third on again (switched before each replay starts; the log marks it with a "[bypass]" line). For each play: the [cores] lines from the first one whose list reader is 10 ms or more after the play starts, the next 12 (60 s); their median list reader ms. The world blocks stay if both "on" medians are lower than the "off" one.
- A REGENERATION.

## Test 348 (the display-list bypass, step 2: bone runs)

Made on test 347.

- **Test 347's log (fb3b27b7)**: Replay 17 then Replay 23: "[draw-check]" 28,672 calls, 28,650 compared, 0
  different, none left to the game (the 22 not compared: the generated run didn't come back to the caller in
  one go). No stall, no error. The check is off from this build (D012_DRAW_CHECK 0; it stays in the file).
- The same log, Replay 17: the list reader 18-29 ms a frame, 36-57 thousand words a frame; matrices: 3,300-8,300
  words a frame still read as commands. Those are the bone matrices in the model drawer's sub-lists (12 BONE
  words and a RET each, called after a BOFS), which the matrix bypass left alone.
- **vita/natives/d012_matrix_bypass.hpp**: bones() takes the sub-list mode: its 12 words become a bone run, a
  NOP with data 0xA70000, the 12 values packed three bytes each in 9 words, and two zero words; the RET after
  it is the game's as before. Same size, same addresses; t2-t4 left as the game's code leaves them. Both the
  hand-written drawer and the generated 0x089B2DE8's splice call it. "Bypass: bone runs" (Engine settings,
  port-src/port/host/d012_camera.cpp) turns it off, logged as "[bypass] bone runs on/off".
- **PortableKit/host/gpu/ge_state.cpp / .hpp**: GeState::kBoneRunTag; the reader takes a bone run in one step
  (stored at the bone index the last BOFS set, as the 12 BONE commands would be; registers_[BONE] the last
  value; a merged draw flushed before it; stopped at the marker when the stall is inside it). It counts in the
  "[reader]" line's "blocks as floats".
- **vita/natives/tests/matrix_bypass_test**: the game side expects bone runs in the sub-list mode; the reader's
  random lists put most of their sub-list bone matrices as runs. 200,000 game-side cases and 192 list runs
  (162,508 draws, every combination of merging, versions, refills and stalls): passed. Planted faults: 19 of
  19 caught (new: a run read short, unpacked wrong, packed from the wrong bytes, written over the RET, the
  stall inside a run ignored). A missing flush before a run can't be told apart: a BOFS always comes first and
  flushes already.
- VitaSDK -O3: d012_camera.cpp and the hooked unit 0108 compile (no new warnings).
- The measurement, fixed before the test: play Replay 17 three times in one battle session ("watch again"): the first with Engine settings > "Bypass: bone runs" on, the second with it off, the third on again (switch it before each replay starts; the log marks it with a "[bypass]" line). For each play: the [cores] lines from the first one whose list reader is 10 ms or more after the play starts, the next 12 (60 s); their median list reader ms. The bone runs stay if both "on" medians are lower than the "off" one.
- A REGENERATION.

## Test 347 (the display-list bypass, step 1: the model drawer's whole subtree by hand)

Made on test 346.

- **Test 346's log (46402ef7)**, five profiles: four in Replay 23 (game code 35.5 / 31.2 / 26.5 / 31.3 ms a
  frame) and one in a stretch that waited on the GPU (14.8 ms a frame waiting). 0x089B2DE8 on its own
  0.66 / 0.59 / 0.56 / 0.52 ms a frame, the matrix upload 0x089A1508 0.33 / 0.24 / 0.14 / 0.23, the whole
  graphics library on its own 3.72 / 3.07 / 2.67 / 3.08 (0x089A12FC, already by hand, 0.61-0.77 of it).
  The model drawer alone can save about 1 ms a frame; it is what the bypass builds on.
- **vita/natives/d012_native_draw.hpp** (+ d012_native_draw_part.hpp, d012_native_draw_texture.hpp):
  0x089B46F8 by hand with everything under it: 0x089B4480, 0x089B2DE8 (1,313 instructions), 0x089BD8CC
  (745), the list writers 0x089B2C1C/2C5C/2C94/2D64/2D90/2DBC/2DD0, the VFPU helpers 0x089BA200/240/280/
  2C4/318/3F0/430, 0x089B1828, 0x089BCD18/CD70/CDA8/CDC0, 0x08935524, and the graphics library's
  0x089A0144/0180/04F4/1508/2568/25C0/296C/2B3C. The same words in the same places, the same overflow
  handling, the matrix bypass as before; the draw hook ([0x09AF71A0]) is called through the runtime.
- The check is on (D012_DRAW_CHECK, as test 331's): each call is made both ways and the generated code's
  result kept; v0, v1, hi/lo, the FPU condition, the VFPU and every address the native wrote are compared.
  A "[draw-check]" line every 4,096 calls; the first five differences are logged and the next two calls
  captured (state_089B46F8_N.bin). Calls for models with flag 0x100 while a draw hook is set are left to
  the game (counted in the line). The check costs time: this build is for correctness, not speed.
- **PC check** (vita/natives/tests/draw_states.{py,sh}, difftest --abi-vfpu against the generated code):
  the real models in a captured battle state (18 found), random flags, chosen-part lists, short or no list
  room: 90 states on three captures of one battle (the same 18-19 models), 0 different. A deliberately wrong closing word is caught.
- Registered in vita/apply_hot_natives.py (NATIVES, NATIVES_WITH_RUNTIME) and d012_hot_natives.hpp.
  0x089B46F8 is not a unit's start (the generator put it in one unit after 0x089B46E8, entry 2), and the
  first 347 stopped the regeneration ("a hand-written function's unit was not found"): apply_hot_natives
  now hooks a native at any entry of a unit, with that entry's number. On a copy of the generated code:
  28 of 28 hooked, --check passes; the PC check rerun through the script's hook: 0 different.
  VitaSDK -O3: the hooked unit (0108) compiles with -Wall, no warnings.
- A REGENERATION.

## Test 346 (the display-list bypass, step 0: where the graphics library's time is)

Made on test 345.

- The user: rewrite it (PLAN_CORES item 6). What is known: in Replay 23's slow stretch (test 327's
  profiles, 7ee48b01) the graphics library (0899E270-089A5FFF) is 3.72 / 3.05 ms a frame on its own, of
  36.2 / 31.9 ms of game code; its largest function, 0x089A12FC (0.78 / 0.66), is already by hand; the
  rest is spread over functions the profile's top-20 list doesn't show. The list reader isn't what holds
  that fight (5-7 ms a frame there; the game thread and drawing are).
- **PortableKit/host/kernel/stall_watchdog.cpp**: the CPU profile adds two lines: every graphics-library
  function with its own time (0.01 ms a frame or more), and the functions outside the library that call
  into it (the nearest caller outside it in the call paths) with the library time under each (top 25).
  These pick the rewrite's first targets. VitaSDK -O3: compiles, no warnings.
- Not a regeneration (PortableKit/host isn't in the fingerprint); 345's regeneration still applies if 345
  wasn't built.

## Test 345 (the sprite natives back: test 343's rule says they stay)

Made on test 344.

- **Test 343's log (6d25c246)**: Replay 17 once, then Replay 23 three times in one battle session ("watch
  again", so the battle overlay stayed and only the first play has a "[sprites] battle in" line; plays 2
  and 3 are timed from the switch's line instead, the rule otherwise as written). Each fight from its first
  [pmu] line of 10 M cycles or more (11-12 s in, the same point of the replay in all three), 15 lines:
  **on 13.2, off 13.4, on 13.2 M cycles a frame** (means 13.25 / 13.54 / 13.28). Lower in each "on" play:
  **0x088D16F4 and 0x088DBE64 stay.** Test 344 had taken them out by test 341's 30 s rule, which test 343
  replaced.
- The natives, their hooks and extract, tests, and d012_camera.cpp are test 342's again (no setting; they
  follow "Hand-written functions"). sprites_test (host g++ -O2, 20,000 elements): 126,365 quads, 0 different.
- A REGENERATION.

## Test 344 (the sprite natives out, by test 341's rule)

Made on test 343 (not run: its measurement was dropped).

- Test 341's rule, fixed before its test, failed on the clean rerun (test 343's entry): **0x088D16F4 and
  0x088DBE64 come out.** The whole-fight numbers that favoured them were read after seeing the data and
  don't decide it.
- Out: vita/natives/d012_native_088D16F4.hpp, d012_native_088DBE64.hpp, make_sprite_quads.py,
  tests/sprites_test.{cpp,sh}, tests/parts_states.{py,sh}; their hooks and the quads extract in
  vita/apply_hot_natives.py; their includes in d012_hot_natives.hpp; the "Hand-written: sprite lists"
  setting and the "[sprites]" lines in d012_camera.cpp (test 342's file again). VMIDT's faster path (test
  331, PortableKit) stays: all generated code uses it.
- apply_hot_natives.py on a copy of generated code: runs, nothing left for the two; VitaSDK -O3:
  d012_camera.cpp compiles, and a hooked unit with the natives' headers.
- A REGENERATION.

## Test 343 (the sprite natives measured again, with a rule over the whole fight)

Made on test 342.

- **Test 341's second log (ecbf407f)**, on / off / on, all three fights starting 12-14 s after "battle in":
  the rule as written (median of the [pmu] cycles 20-50 s after "battle in", lower in each "on" play)
  **fails**: 14.07 / 14.29 / 14.61 M. Test 342 had kept the natives on the first log's re-aligned windows
  (a comparison chosen after seeing the data): wrong. Over the whole fight (12-87 s, 15 lines, again
  chosen after seeing the data): 13.41 / 13.78 / 13.18. The [hot] shares over the fight: 0x088D16F4 2.2 /
  3.8 / 2.3%, 0x088DBE64 1.1 / 0.7 / 1.1%: about 1.2% of the game core less with them. At the same point of
  the same replay the [pmu] lines differ by 1-2 M between plays, so a 30 s window (6 lines) can't settle a
  1-3% change. The heap guard failed again (6.11 / 6.40 / 6.12 ms a second): out, as in 342.
- **Tried, not kept**: the quad loop's rounding (round.w.s) in single precision where exact. The test over
  all 2^32 floats (tests/round_word_test.cpp) found one wrong value at first (0x3EFFFFFF, where x + 0.5 isn't
  exact in floats), then none; sprites_test 0 different in 312,990 quads. But on the PC the loop ran
  16.10 M instructions instead of 15.98 M (5,000 elements), and on the Vita's Cortex-A9 a double add costs
  about what a single one does: no gain shown, so reverted with its test. The rest of what the natives run
  (the parts' rotations, multiplies and identities) is exact VFPU emulation through the context; plain
  float versions would need the random-state cycle again for about 0.2% of the frame: not done.
- **The setting is back**: "Hand-written: sprite lists" and the "[sprites] ..." lines, as in test 341
  (d012_camera.cpp, d012_native_088D16F4.hpp, d012_native_088DBE64.hpp: test 341's again).
- **Rule, fixed before the test**: three plays of Replay 23, on / off / on. Each play's fight starts at its
  first [pmu] line of 10 M cycles a frame or more after "[sprites] battle in"; from that line, the next 15
  [pmu] lines (75 s). The natives stay if that median is lower in each "on" play than in the "off" play;
  otherwise they come out.
- A REGENERATION (the natives' headers changed from 342).

## Test 342 (the sprite natives stay, their switch out; the heap guard out)

Made on test 341.

- **Test 341's log (7f18bc30)**, three plays of Replay 23, on / off / on:
  - **The rule's anchor failed**: the replays reached the fight 15, 26 and 42 s after "[sprites] battle
    in" (loading and the intro took longer each time), so in the third play the 20-50 s window held 6 s of
    fight (median 1.93 M cycles a frame) and can't be compared. The three plays show the same sequence of
    [pmu] values once the fight starts, so the medians were taken over the fight's first 30 s instead (6
    lines each; a change made after seeing the data): **on 13.65, off 14.5, on 13.85 M cycles a frame**.
    Each "on" is lower, by about 5%: **0x088D16F4 and 0x088DBE64 stay**. fps median 29.4 / 29.5 / 30.0.
  - **The heap guard**: in the first play its window does hold the fight; its median there was **6.16 ms
    a second**, over the 6.0 limit (the other two: 1.29, 3.17, their windows partly before the fight).
    Each call cost about 0.6 ms (its walks of whole heap lists); while a battle loads, up to 82 ms a
    second. **It comes out.** No header was put back in this log.
- **d012_heap_overflow.cpp**: the header guard and its cost line out; the extra memory's freed-block sweep
  (test 337) stays, and the stall's heap walk (test 332) too.
- **d012_camera.cpp, d012_native_088D16F4.hpp, d012_native_088DBE64.hpp**: the "Hand-written: sprite
  lists" setting and g_sprites_on out (the two natives follow "Hand-written functions" like the others),
  and the "[sprites]" log lines with them.
- Checked: sprites_test (host g++ -O2, 20,000 random elements): 126,365 quads, 0 different. The native
  headers compile on the host; VitaSDK -O3: d012_heap_overflow.cpp and d012_camera.cpp compile (the one
  warning is the old one in hle_extension.hpp).
- A REGENERATION (the natives' headers changed).

## Test 341 (the sweep's log line; what the heap guard costs; the sprite natives measured)

Made on test 340.

- **Test 340's log (2a9ef2b9)**: six battles in 29 minutes, no stall, no crash. The first battle took
  1033 KiB from the extra memory for GRAPHICS::GRAPHICS (9225 KiB in use with the effect pools); at the
  start of the second and third the sweep gave back 222 blocks (1257 KiB) and 217 blocks (1184 KiB): what
  the earlier builds lost each battle. No heap logged out of room after the first battle.
- The sweep's line printed "zu blocks": the Vita's printf has no %zu, so the arguments after it shifted
  (its "1 KiB (0 KiB extra in use)" lines are a block count and a size, not sizes). Its numbers above are
  read with that shift. Its limit (the first 8, then every 50th) also hid battles 4-6.
- **d012_heap_overflow.cpp**: the count printed with %u; the line logged whenever a sweep gives back
  64 KiB or more (once a battle, about), the small ones not at all.
- **The heap guard's cost**: "[heap] guard: X ms a second over N s (C alloc and free calls a second)",
  every 5 s while it runs (its check and copy timed with the steady clock). **Rule, fixed before the
  test**: the guard stays if the median of its lines from 20 to 50 s after each battle starts is under
  6 ms a second (0.2 ms a frame at 30 fps); otherwise it comes out.
- **The sprite natives (0x088D16F4, 0x088DBE64; item 4a)**: measured with the setting "Hand-written:
  sprite lists", three plays of Replay 23: on, off, on (the "[sprites] battle in; ... on/off" line marks
  each battle's start). **Rule, fixed before the test**: they stay if the median of the [pmu] lines' "a
  frame X M cycles" from 20 to 50 s after the battle starts is lower in each "on" play than in the "off"
  play; otherwise they come out.
- VitaSDK -O3: compiles, no warnings. Not a regeneration.

## Test 340 (the leak fix back; the diagnostic log lines out)

Made on test 339.

- **Test 339's log (fec576c0)** settles both questions:
  - The assists: "assist character 7 asked in costume 8 ...: objentry has assist rows for costumes 1 2 3
    9 (NOT this one: the game loads costume 1)". The look the user had picked has no assist model; with
    costume 9 (which has one) the assist loaded in it. Not the port's doing, nor test 337's.
  - The leak, with test 336's heap code: extra memory in use 9236 KiB after the second battle, up to
    10240 KiB in the third, and GRAPHICS::GRAPHICS again saying 6462 KiB in use with no gap (the inlined
    free taking the extra blocks' sizes off its count). Test 337's fix is needed.
- **d012_heap_overflow.cpp**: test 338's again (test 337's fix: blocks the game frees with its inlined free
  are marked and given back).
- **d012_costume.cpp**: the assist lookup log (test 338) and the log of Square in the menus off CPU Select
  (test 333) are out: both answered what they were for.
- heap_free_test.py: 0 of 32 wrong. VitaSDK -O3: both files compile, no warnings. Not a regeneration.

## Test 339 (test 338 with test 337's heap change taken out, to compare)

Made on test 338.

- The user: the assists' looks were fine before test 337. The code doesn't show how (test 337's new code
  runs only once a heap has run out, and none did in its log), so this build settles it:
  port-src/port/host/d012_heap_overflow.cpp is test 336's again (the extra memory freed by the game's
  inlined free is not given back; the header guard walks its copy). Test 338's file is kept at
  /home/claude/work/held/d012_heap_overflow_test338.cpp, out of the tree. The assist lookup log stays.
- Assist looks right here and wrong on 338: test 337's change is the cause. Wrong on both: it isn't.
- VitaSDK -O3: the file compiles. Not a regeneration.

## Test 338 (each assist's look lookup logged, with the assist rows objentry has)

Made on test 337.

- **Test 337's log (69bc78e4)**: three battles; the user: the assists' looks chosen in the menu show in
  the menu but the assists load in their default look. Nothing of the port's touched an assist: the hook
  at 0x088FB934 leaves assist lookups alone except in the game's same-look check, which didn't fire (no
  "same-look" line); no heap ran out, so test 337's dressed blocks never ran. Cause not found.
- The game looks up an assist's object row by character, costume and the assist flag; without an assist
  row for that costume it loads costume 1. Model mods only replace model files; the rows come from the
  game and its DLC. In test 230's battle snapshot, fighter and assist rows differ (Cloud: fighter 0-3, 8, 9,
  assist 0-3, 9; Terra: fighter 0-5, 8, 9, 11, assist 0-4, 11); whether that matters here isn't known.
- **d012_costume.cpp**: every assist lookup (0x088FB934 with the assist flag) is logged once per character
  and costume: "[costume] assist character C asked in costume K from 0x...: objentry has assist rows for
  costumes ... (this one included / NOT this one: the game loads costume 1)". Only while the hook is armed
  (Identical costumes on, the default, or a CPU look chosen). VitaSDK -O3: the file compiles.
- Not a regeneration.

## Test 337 (blocks from the extra memory freed by the game's inlined free are given back)

Made on test 336.

- **The cause of the ~1 MiB a battle** (test 336's second log): the recompiler copies the game's heap free
  (main 0x0885C538) into its callers, 140 places in the generated code; those frees never reach the port's
  hook. For a block taken from the extra memory, such a free (1) never gave it back, (2) took the block's
  size off the heap's count of bytes in use (GRAPHICS::GRAPHICS said 5133 KiB in use with no gap left), and
  (3) wrote zeros to guest addresses 0 and 4 (its unlink, through the block's header of zeros).
- **d012_heap_overflow.cpp**: each block taken for a heap gets, at every distance from its pointer that the
  free may use (16, the heap's alignment's, the block's own; up to 256 bytes), a header whose next and
  previous both point at an 8-byte freed mark before it and whose size is 0. The copied free's unlink then
  only writes the mark's address into the mark (and takes 0 off the count). Before the extra memory is used
  again (each time a heap runs out), the blocks whose mark is set are given back, logged ("N blocks the game
  freed by its inlined free given back"). Frees through the hook give back as before. A heap whose
  alignment puts the header further back than 256 bytes is logged, not covered.
- The header guard walks the heap's list as it is (a block unlinked by a copied free is left alone) and
  puts back only a header still in the list. Its table of who asked for each block is cleared at 65,536
  entries (copied frees never erase theirs).
- **vita/natives/tests/heap_free_test.py**: the free modelled from its disassembly, on 32 cases (block
  alignment 16-128, heap alignment 4-128, the free given 0 or the block's alignment): test 336's blocks,
  all 32 changed the count and wrote to 0 and 4; test 337's, 0 of 32 wrote anything but the mark, and every
  mark was set. VitaSDK -O3 and host g++: the file compiles, no warnings. Not checked on the Vita.
- Not a regeneration.

## Test 336's second log (690f5368): the fixed mods, four battles, no overrun

- The user fixed the Cloud mod (two mods had been merged into one). Four battles, 629 s: no header put back,
  no stall, no crash; the look picker worked each time (Terra DLC 1, Cloud DLC 5). So the overrun of test 334
  and 336's first log came from the broken mod's data.
- GRAPHICS::GRAPHICS ran out in every battle and took blocks from the extra memory: extra in use 9473 KiB
  after the 2nd battle, 10497 KiB after the 3rd, 11520 KiB after the 4th (8192 KiB of it the effect
  pools). About 1 MiB more each battle; whether that is the game keeping things or blocks not given back
  isn't shown. At that rate the 24 MiB left lasts about 13 more battles in one session.

## Test 336's result (log be810cd0): the guard caught the overrun; the battle ran, then a jump to 0

- The guard put back one header, at 78.79 s while the battle loaded: FIELD::MEMORY block 0974B3B0's header read 0027B3F0 09740028 00000040 002A8A10 (was 0974B3F0 0974AE00 00000040
  0A238A10): the low halves kept, the high halves replaced by 16-bit numbers counting up (0x27, 0x28, 0x2A),
  every 4 bytes. The block before it: data 0974AE10, 1440 bytes asked, asked for from return address
  0x0884212C moments before; it was written past its end. No hang: the battle loaded and ran at 30 fps.
- At 100.6 s the game jumped to address 0 (ra 0x08834C70, v0 0) and the runtime stopped. Not shown to be
  from the overrun (its data past the header stayed where it landed), but likely.
- The user: Cloud's mod came out as two mods merged into one; a broken mod would explain data larger than
  the block the game sized for it. Checking the mods first.

## Test 336 (a guard on the game heaps' block headers: a header written over is put back and its culprit logged)

Made on test 335.

- **Test 335's result (log 08475972)**: the look picker works (CPU Terra stepped to Alt 1, Alt 2, DLC 1 and
  loaded in DLC 1). The battle load with the four high-poly mods hung as in test 331: GRAPHICS::GRAPHICS got
  9 MiB from the extra memory (no effect allocator ran out this time), then from 61 s the game thread looped
  in heap alloc (0x0885C6CC, ra 0x088DB070). Test 332's stall report says why: **FIELD::MEMORY (095CD080)'s
  block list breaks at block 09788CF0, whose header reads 00278D30 09780028 00000040 002A0010** and goes on
  002C002B 002E002D 0030002F: 16-bit numbers counting up, written over the header. The block before it ran
  past its end. Which data that is, and who wrote it, the log doesn't say.
- **port-src/port/host/d012_heap_overflow.cpp, the header guard**: after each of the game's alloc and free
  calls on a heap (main 0x0885C6CC, 0x0885C538), a copy of its block headers (16 bytes each) is kept; before
  the next call they are compared. A header whose link no longer points forward within the heap is put back
  from the copy (the hang's cause), and logged: its words before and after, when the heap was last called,
  and the block before it (the one that ran over) with its size and the return address that asked for it
  (every alloc's return address is kept by its data pointer until freed). A link that changed but still
  points forward is taken into the copy without a word. Heaps of more than 8192 blocks, or already broken
  when copied, aren't guarded (logged once each). At most 16 lines.
- What it does not do: the data that ran over stays where it landed past the header (in the next block's
  data); the game may still misbehave there. It keeps the allocator out of the loop and names the writer,
  for a real fix (a bigger block for that caller, or the cause of the overrun).
- Cost: two walks of the heap's list for each alloc and free, not measured. VitaSDK -O3: the file compiles,
  no warnings. Not checked on the PC.
- Not a regeneration.

## Test 335 (the look picker finds the select screen through the menu's scene, not at a fixed address)

Made on test 334.

- **Test 334's result (log 206fc4c6)**: both effect allocators got their 4 MiB joined on (09396000 and
  09B85700 kept, extra at 0A000040 and 0A400080); no out-of-room line, no stall. The look picker still did
  nothing, and its prompt was gone. Its new line says why: at 312 s the words at the fixed screen address
  were not a screen (phase 0x09745540, list ffff,a12f,5e); at 301 s they were a stale one (phase 2).
- **The cause** (not test 332's pools; that diagnosis was wrong): the select screen object is menu heap
  memory and moves when what the menu allocates before it changes. The picker read it at 0x09705540. One of
  test 234's own snapshots (z1/snap_4) already has it at 0x09745580; with DLC model mods it moves every time.
- **d012_costume.cpp**: the screen is found through the menu's scene object, [0x08A87EAC] (menu data), at
  [[scene + 0x864] + 0x92C] (the builder called at menu 0x08AA0F10), else [[scene + 0x14C] + 0x920] (the one
  called at menu 0x08A87B28; read from the code only). A candidate counts only if its +0x28 points at a
  workspace whose layout row list starts 0, 1, 2. The fixed addresses 0x09705540 and 0x097055C0 are gone.
  The other three builders (menu 0x08A5BAB0, 0x08A69F10, 0x08B2F4CC; other modes) aren't covered.
- Checked (x86, the same rules in Python) on the 17 menu snapshots of tests 233-235: the screen found on all
  14 with the menu in, including the moved one; CPU Select (character 5, 3, 5, 3) on exactly the four CPU
  Select ones; Player Select and the others not. VitaSDK -O3: the file compiles, no warnings.
- Test 333's Square log line now also gives the screen's address. Test 334's effect pools stay.
- Not a regeneration.

## Test 334 (the effect allocators keep their pools; 4 MiB joined on after each)

Made on test 333 (which kept 0x09B4CF80 out of it; not tested).

- **port-src/port/host/d012_heap_overflow.cpp**: both effect allocators are set up over the game's own pool
  again, at its own address; then 4 MiB from the extra memory is joined on to the end of its block list. The
  pool's last 64 bytes become a locked block of size 0 that links to a free block in the extra memory, closed
  by another locked block. The allocator (alloc, free, compaction, lock; disassembled, its block layout in the
  file's comment) only follows links and sizes, takes the first block that fits, never moves or joins a
  locked block, and sizes free space by the next header's address, so nothing spans the gap. Alloc only
  reaches the extra memory when nothing in the pool fits: what the game puts in its pool stays where it is
  on the PSP (the pool is 64 bytes shorter). Test 332 moved whole pools, and the look picker lost the select
  screen. The extra memory goes back at tear-down or a second set-up. If the pool isn't one free block
  right after the game's set-up, nothing is joined, and the log line says so.
- **vita/natives/tests/effect_join_sim.py**: the allocator modelled in Python from its disassembly, run over
  the joined layout: 40 runs of 4,000 random allocs (8 B-600 KiB), frees, locks and compactions; after each
  step, the list links back and forth, every block lies in the pool or the extra memory, the blocks are
  contiguous except across the gap, and each live block's first and last bytes are where its header says.
  0 failures; 9,757 blocks went to the extra memory; failed allocs 5,789 joined vs 8,363 with the pool alone.
- d012_costume.cpp's Square log and wider range checks stay from test 333.
- VitaSDK -O3: d012_heap_overflow.cpp compiles, no warnings. Not checked on the PC or the Vita.
- Not a regeneration.

## Test 333 (the CPU look picker back: the per-mode effect allocator keeps its own pool)

Made on test 332.

- **port-src/port/host/d012_heap_overflow.cpp**: only the start-up effect allocator (0x09B4D420) gets a
  bigger pool from the extra memory; 0x09B4CF80 is set up over the game's own pool again, as before test 332.
  Both set-up lines now give the game's own pool address.
- **d012_costume.cpp**: Square in the menus that isn't taken as CPU Select logs the screen's words (at most 8
  lines), so a failure next time shows which check missed. The look list's range checks reach 0x0C000000
  (the end of the extra memory); d012_test_switches.cpp's too.
- VitaSDK -O3: the three files compile, no new warnings. Not checked on the PC.
- Not a regeneration.

## Test 332's result (log c2b55968): the CPU look picker broken

- Square on CPU Select did nothing: no "[costume] CPU character" line in the log (test 331's log has 19).
  From test 331 to 332 only d012_heap_overflow.cpp could change it (the other changed files are the
  natives' check, the stall watchdog and paperwork). The picker reads the select screen at fixed addresses
  (0x09705540, workspace 0x097055C0). Test 332 moved both effect pools into the extra memory, so whatever the
  game puts in them moved too. 0x09B4D420's pool (0x09B85700-0x09F62700 in test 328's captures) can't hold
  those addresses; 0x09B4CF80's pool in the menus wasn't captured. That it holds the select screen is the
  likely cause, not shown; test 333's log says (the picker's lines, and the pools' addresses).
- Set-up was called once for each allocator in the whole log (6.28 s and 6.31 s), a battle included.
- No hang, no stall, no out-of-room line in this log (one battle).

## Test 332 (the effect allocators get bigger pools; a stall walks the heaps; the parts check out)

Made on test 331.

- **The effect allocators** (port-src/port/host/d012_heap_overflow.cpp): set up over a pool of their own size
  plus 4 MiB from the extra memory (main 0x08867310 hooked), whole, so their blocks stay contiguous (they are
  numbered, and moved to close gaps). 0x09B4D420 (3.86 MiB, set up once at start-up) becomes 7.86 MiB;
  0x09B4CF80 (2.2 MiB, set up each mode) 6.2 MiB, given back when torn down (0x08867338 hooked) or set up
  again. The game's own memory for each is still taken and freed as before (unused). A "[heap] the effect
  allocator at ..." line says what each got; the "out of room" line stays. Before: only logged.
- **Heap blocks up in the extra memory that aren't the port's** (a heap made inside one of its blocks, or in
  an effect pool) now go to the game's free and usable-size; before, free skipped them and usable-size said
  0. Heaps there may take extra blocks too (the check was "below 0x0A000000").
- **A stall walks the heaps**: the stall watchdog calls the port once a stall (d012_stall_report, weak in
  PortableKit/host/kernel/stall_watchdog.cpp); it walks every heap the game made (from the start and from
  alloc's search start) and both effect allocators' lists, and logs where one breaks (a link out of memory,
  a loop) with the block's words, or that they all end where they should.
- **0x088DBE64's check is out** (test 331's result below); the native stays, hooked without the runtime.
  difftest on test 328's states and 60 more random states: 0 differ. VitaSDK -O3: unit 0053,
  d012_heap_overflow.cpp and stall_watchdog.cpp compile, no warnings.
- Not checked on the PC: the pools (the game's own set-up and allocator on a bigger range) and the stall
  report. The next log says.
- A REGENERATION.

## Test 331's result (log ee241c96): the check clean; a hang with two heavy DLC mods

- [parts-check]: 968,192 calls, 968,107 compared, 0 different (the rest: the generated code didn't come back
  to the caller, not compared). Replays 23, 20, 19, 17 and several fights.
- **The hang** (979.6 s on): Cloud's DLC 1 costume replaced by a KH model mod against Lightning's DLC 6
  replaced by a 2B model, both with assists. Loading the battle, GRAPHICS::GRAPHICS ran out and got 2.6 MiB
  from the extra memory, and **the effect allocators ran out for the first time in any
  log** (10 times in 1.2 s: 30-192 KiB from 0x09B4D420, 563 KiB from 0x09B4CF80; only logged, the game got
  nothing). 0.1 s later the game thread stuck for good in the heap allocator (0x0885C6CC, called from
  0x088DB068 with [0x089D7830]+8 or +4): no frame from 983.6 s to the end of the log (1086 s), no HLE call,
  no preemption. The allocator walks a heap's block list until its end; a list that never reaches its end
  loops forever (a link of 0 reads guest address 0 here, which the PSP would fault on). Which heap and what
  broke it the log doesn't say: the effect allocators running dry just before is the likely cause, not shown.
  The caller allocates from the object at [0x089D7830], the one 0x088DBE64 takes its records from; with the
  check on, 0x088DBE64's writes were the game's own, and 0x088D16F4's native allocates nothing.
- The mods: .edat files (encrypted; the model files 2.0 and 2.2 MB); not opened.

## Test 331 (0x088DBE64's subtree by hand, check on; VMIDT faster for all code; the quad loop tightened)

Made on test 330. Its result had the rule (frame-level cycles) unable to see a change this size; the
function's own share had halved. Asked for a better rewrite: the subtree it calls, then.

- **0x088DBE64 and everything it calls, by hand** (natives/d012_native_088DBE64.hpp, new; 9 functions, 1,391
  instructions, nothing calling out): the sprite parts' animation walk. Per track, the key whose span holds
  the time (or a looping one), its position eased, the part's matrix built (0x088DB650: offset and scale
  eased, a sine wobble for kinds 2 and 3, three rotations), multiplied by the parent's; children recursed
  into, or an 80-byte record taken (at most 170) and the quads' vertices counted. The VFPU is used through
  the same context calls as the generated code (exact, prefixes included); the identity is written directly
  when no prefix is pending; the sine (0x089A2C70) and everything else is plain C++. The frames are the game's.
  Hooked at its entry, with the runtime (for the check); the same setting as 0x088D16F4 switches it.
- **The check is on** (kCheck): each call runs the native with its writes logged, undoes them, runs the
  generated code from the same registers and keeps its result; v0, v1, the VFPU and its control registers,
  the FPU condition and every address the native wrote are compared. [parts-check] line every 512 calls;
  after a difference the next two calls are captured (state_088DBE64_N.bin). Slower while on.
- **VMIDT (AllegrexContext::execute_vfpu_matrix_init)**: with no prefix pending it writes the identity,
  zeros or ones directly instead of going through the prefix rewrite. For every game function using it (108
  places in the main code). 921,600 random cases (every register, size, operation, with and without
  prefixes) the same as test 330's; a planted fault caught. 88 -> 37 ns a call on the PC.
- **The quad loop** (d012_native_088D16F4.hpp): trunc.w.s cast directly in range; the matrix's zero terms
  left out when the z column is finite (they change only a zero's sign, which the rounding loses).
- **Checked on the PC**:
  - difftest on test 328's three states (0x088D16F4, so 0x088DBE64 inside it): 0 differ, VFPU and FPU
    condition included (--abi-vfpu, new in PortableKit/tools/difftest);
  - 0x088DBE64 alone on 700 random states (tests/parts_states.py, new: trees of tracks and keys of every
    kind and flag, children three deep, records near and at the limit, a parent matrix or none, prefixes
    pending 5% of the time): 0 different. One kind of difference was left out of the random data: NaN
    weights, where only the NaN's payload differs (which operand an add passes on: the compiler's choice);
  - its sine against the generated one on 4,000,000 inputs (any bit pattern): 0 different (it found a
    constant typed wrong at first);
  - 27 planted faults: 22 caught; not caught: two 1-ulp changes in the sine's polynomials (rounded away),
    the records running out when nothing was counted yet, a period of 0 (inf either way), and one FPU
    condition write later overwritten;
  - the check itself: on, the three states and 40 random ones 0 differ (the generated result kept, the
    native's writes undone); with two planted faults it reported "memory differ" and "VFPU differ";
  - tests/sprites_test.sh still 0 different; VitaSDK -O3: unit 0053 compiles with the check and without.
- **Host instructions** (callgrind, x86, test 328's state 2, the same 102 runs; 0x088D16F4 with its callees):
  test 328's code 57.7 M; the generated code with the new VMIDT 44.9 M; this build (check off) 31.9 M.
  0x088DBE64's subtree: 18.3 M, 11.8 M, 9.8 M: most of its gain is the VMIDT change, which the generated
  code gets too; by hand it is 17% under that. State 1: 15.7 M, 13.2 M, 7.3 M.
- The measurement rule for the test after this one is still open (see test 330's result).
- A REGENERATION (PortableKit/include changed: every unit is rebuilt).

## Test 330's result (log 8a0763bd): the rule says out; the function's own share says it works

- Three plays of Replay 23 without leaving the battle (one "battle in" line, at 113.9 s; the setting turned
  off at 235.8 s and on at 357.7 s). Each play's fight starts with the same 0.33 s hitch (game code at
  0x08AA7298): 117.9, 240.1, 360.7 s; each ends with an autosave: 225.2, 343.3, 455.5 s. The windows are taken
  from those starts (play 1 from "battle in" gives the same median).
- **The rule** (game core median cycles a frame, [pmu], 20-50 s in): on 14.44 M, off 14.02 M, on 13.90 M.
  The first "on" play is not lower: by the rule, taken out.
- **But the rule can't see a change this size**: the 5-s values run from 10.2 to 17.1 M within each window,
  and what the rewrite aims to save is about 0.3 M a frame. Over the whole fights the medians are 12.84 /
  13.08 / 13.31 M (on / off / on), and fps 28.42 / 28.47 / 28.19, all within that noise.
- **The function's own share** ([hot], 0x088D16F4 with its callees, the whole fights): median 1.95% on,
  3.8% off, 2.1% on (means 1.95 / 3.49 / 1.91%): roughly halved in both "on" plays, about 0.5 ms of a 33-ms
  frame, as the PC measurement said. Not the rule fixed beforehand.
- Nothing else in the log out of the ordinary (menus, the replay load, three autosaves).

## Test 330 (0x088D16F4 by hand: the check out, its own setting, measured in three plays of Replay 23)

Made on test 329.

- **The check is out** (natives/d012_native_088D16F4.hpp). The quad loop's statements stay for a pending VFPU
  prefix. tests/sprites_test.cpp now does the comparison itself (both on the same memory, frame and VFPU
  restored between): seeds 1, 7, 8 at -O3 and 9 at -O2, 50,000 elements each: 0 different; five planted
  faults caught again. difftest on test 328's three states: 0 differ (VFPU and FPU condition included), and
  with each of four callees made to fail: 0 differ. VitaSDK -O3: unit 0051 and d012_camera.cpp compile.
- **New setting**: "Hand-written: sprite lists" (the Developer page, under "Hand-written functions"; on at
  every start): off, 0x088D16F4 declines and the generated code runs. The log gets "[sprites] hand-written
  sprite lists on/off" when it changes and "[sprites] battle in; ... on/off" when a battle starts.
- **To do on the Vita**: Replay 23 three times from the start, with the setting on, then off, then on (hold
  SELECT between plays). Let each play run past 50 s.
- **Rule, set before the test** (as in test 329): for each play, the median of the [pmu] core 0 "a frame N M
  cycles" values between 20 and 50 s after its "battle in" line. Kept if both "on" plays are lower than the
  "off" play; otherwise taken out.
- A REGENERATION.

## Test 329's result (log 0d3d73f3): the check, 0 different

- [sprites-check]: 25,600 calls, 587,225 elements (2,257,111 quads) built both ways and compared, 0
  different; none by the game's statements (no VFPU prefix was ever pending); nothing captured. Replay 23
  (82-183 s), then Replay 17 (190-342 s) and its results screen to the end (about 4 elements a call). The
  function is also called on the menus with nothing to draw (0 elements).
- Nothing broke. Speed isn't comparable (both versions ran): the [hot] share of 0x088D16F4 rose from 3.1% to
  4.9% in Replay 23 and from 4.0% to 7.5% in Replay 17 (test 327's log 80514b07 against this one). Replay 23:
  fps 28.0 (28.1 in 327), game core 12.26 M cycles a frame (12.17); Replay 17's fight: 28.5 (29.0), 12.82
  (11.89). The GRAPHICS heap's "out of room" at Replay 17's start is in 327's log too.

## Test 329 (0x088D16F4, the battle's sprite lists, by hand, shipped with its check on)

Made on test 328.

- **What 0x088D16F4 does** (read from its code): for each sprite list of a battle object (a chain through
  +36; skipped when hidden or flagged), 0x088DBE64 counts each part's quads, vertex memory for all of them is
  taken from the display list (0x089A00F4), and each element's quads (10-byte records: flags, a texture rect
  index, two corners) become four vertices: texture coordinates from the rect (flags 1 and 2 flip them), a
  colour per corner (one colour, the material's, or the material's times the rect's corner colours), and the
  corners either offset (and scaled) or put through the element's 4x4 matrix (0x089A3F40, VTFM4). The quads go
  out in batches with 0x089A05F0 (sceGuDrawArrayN, strips of 4); a batch ends when the blend mode changes
  (blend state written first, 0x089A12A4) or an element draws with flag 4. In the three states: 50-200 quads
  a call, every corner path used.
- **By hand** (vita/natives/d012_native_088D16F4.hpp, new, hooked at its entry; behind "Hand-written
  functions"): the whole function, the GE helpers it inlines included; every call out goes through the
  runtime with the frame and the callee-saved registers as the game's code has them, so a call that doesn't
  come back leaves a state the generated code carries on from. The quad loop is the part that counts: values
  stay in host registers, VTFM4 is done on floats in the runtime's order (sums from 0, column by column) and
  the VFPU is written once per element as the last VTFM leaves it, round.w.s without the library floor. With a
  VFPU prefix pending (never seen), the loop runs the game's own statements, extracted from the generated
  code at build time (make_sprite_quads.py, run by apply_hot_natives.py; not in the source tree).
- **The check is on** (kCheck): every element's quads are built both ways and the game's statements' result
  is kept; the vertices, the colour slots, the vertex and batch counts, f20/f22 and every VFPU lane are
  compared. The log's [sprites-check] line, every 512 calls, gives the elements and quads compared and how
  many differed (with each of the first five differences on a line of its own); after a difference the next
  two calls are captured as ux0:data/D012/state_088D16F4_N.bin. Slower than 328 while it is on (both run).
- **Checked on the PC**:
  - difftest on test 328's three states against the generated code: 0 differ, at the return v0, v1, s0-s7,
    gp, sp, fp, f20-f31, every VFPU lane and its control registers and the FPU condition, every call's
    arguments, and all memory outside the frame; with each of its six callees made to fail in turn (the
    generated code finishing from the native's hand-over): 0 differ;
  - vita/natives/tests/sprites_test.sh (new): the quad loop on random elements (every corner and colour path,
    flips, rects past the table, NaN, infinity, signed zeros, values past the int range, prefixes pending)
    through the check: x86 -O2 and -O3, seeds 7-9, 50,000 elements each: 0 different; ARM (Cortex-A9, NEON,
    -O3, under qemu): 6,000, 0 different;
  - 27 planted faults caught (flips, colour shifts and clamps, the corner paths, the matrix's columns and
    its zero term, the rounding's range, the depth counter, z, the blend command's v1, the colour blend, the
    vertex memory's size, the batch's start, the VFPU left behind, f20, the counts). Two were seen by neither
    test: the FPU condition bit not set (later calls overwrite it in these states) and the matrix sums started
    from -0 (different only when every term is -0);
  - host instructions in the function itself (callgrind, x86): 13.7 M -> 6.4 M (state 1), 31.1 M -> 14.9 M
    (state 2) over the same runs; a whole call, callees included: 11.4 -> 7.2 us, 43.8 -> 32.3 us.
  - VitaSDK -O3: the hooked unit compiles with the check and without it, no warnings.
- **Out**: test 328's capture native (d012_capture_points.hpp) and d012_battle_seconds (d012_camera.cpp).
- apply_hot_natives.py: the extracted statements generalized (EXTRACTS); a hook whose arguments changed is
  replaced.
- The decision rule for the measurement (the next test: the check out, a setting for this rewrite alone),
  fixed now: three plays of Replay 23 from the start, on / off / on; it stays if the game core's median cycles
  a frame ([pmu]) over 20-50 s after the battle starts are lower in each "on" play than in the "off" play.
- A REGENERATION.

## Test 328's result (log, three state files)

- The battle overlay went in at 72.7 s; the states were written at 101.6, 120.0 and 135.5 s. All three are
  whole (212 registers, 64 MB of RAM) and replay on the PC: the generated code against itself 0 differ.

## Test 328 (0x088D16F4's entry states captured in Replay 23)

Made on test 327.

- **What**: three entry states of 0x088D16F4 for writing it by hand on the PC (difftest, then the rewrite
  with its check on in the next build). natives/d012_capture_points.hpp (new) hooks it with a native that only
  captures and declines, so the generated code runs as before. It writes one call each at about 20, 35 and
  50 s after the battle overlay goes in (d012_battle_seconds, from d012_camera.cpp's overlay hook), first
  battle only, as ux0:data/D012/state_088D16F4_<n>.bin.
- **To do on the Vita**: from the start, load Replay 23 and let it play; three files, each a pause of several
  seconds while it is written. Don't read speed from this run. The files hold game memory: kept local.
- Removed once the files are in. VitaSDK -O3: the hooked unit (0051) and d012_camera.cpp compile.
- A REGENERATION.

## Test 327's result (logs 80514b07 and 7ee48b01)

- Nothing broke. Log 80514b07: 19 fights. Most are near 30 during the fight and GPU-bound at the finish
  (flip 5-15 ms, the picture 40-85 ms behind). Replay 23 (and the live fight it was saved from) is held by the
  game thread: 25 of its 31 slow seconds had the game thread at 33-45 ms a frame while the renderer had room
  (the game waited 0.02 ms a frame for it; list reader 18-29 ms, drawing 17-27 ms). Its finish is GPU-bound.
  The two draw logs (1132 and 1648 s) were taps while wiping the screen: each held the game 5-10 s.
- Log 7ee48b01: three CPU profiles in Replay 23. The two in the slow stretch (26.2 and 29.0 fps; game code
  36.2 and 31.9 ms a frame): 0x089B1994 1.84 / 1.90 ms on its own, **0x088D16F4 1.67 / 1.54 ms on its own
  (2.74 / 2.44 with its callees)**, the second largest; the graphics library 3.72 / 3.05 ms in all; the model
  module 3.35 / 3.07; collision 1.75 / 0.99. 0x08B37604 only 2.3-2.5 ms. 0x088D16F4 is entered mostly through
  0x088D15BC > 0x088CED50 (about 1 ms) and 0x088D15E0 > 0x088CEE0C (about 0.55 ms); 1,187 instructions, it
  writes GE state through the graphics library and many 16-bit values: a draw builder, battles only.
- Next: 0x088D16F4 by hand (test 328 captures its states), then the display-list bypass for battles.

## Test 327 (measuring code removed, comments shortened)

Nothing new to measure: play as usual and check nothing broke (pictures, menus, music, the Settings page,
the corner taps).

- **Timed tests gone.** host/bench/timed_tests.* (the SELECT menu's map draw test, loops A/B, render-memory
  A/B, the contention modes) replaced by host/bench/cpu_profile.*: the top-right corner tap and the menu's
  CPU profile still record 30 s after 5 s of settling ([cpu-profile] lines; a stall of 1 s or more discards
  it). The test's PC test (tests/timed_tests_tests.cpp) is gone too.
- **Renderer** (gxm_renderer.cpp, 6,849 -> about 6,040 lines). Switches nothing set any more are fixed at
  their only value and their off paths removed: pipe-index cache, grouped draws, half precision, direct
  reads, effect trimming, palette expansion, opaque draws (and by vertices), short off-screen targets,
  exact alpha, strip batches, 16-bit textures, EX Revenge filter, resident vertices, GPU vertices (all on);
  the batch census (off); vertex buffers in uncached memory, the depth buffer in video memory (the memory
  moves at a flip are gone). Removed with them: the GPU-off and draw-dropping test modes, the 150-frame
  report lines nobody read any more (vertex kinds, reuse, render to texture, effect trim reasons, HUD hold,
  opaque reasons, resident slabs, texture decode costs, EX Revenge, palette reads, merges, the compiler
  shadow, unshown buffers, hand-off bytes, state changes, the census, buffer copies) and their counters in
  the draw paths, and the full-screen flash log. Kept: the per-frame timing lines ([gxm] per frame,
  scenes, textures, rendering thread, files), the GPU profile, the draw log and the stage sampler.
- **List reader** (ge_state.cpp): the display-list compiler's shadow run removed (it checked 1 call in
  1,009 and tracked every command of every list), the per-command program-change counters and the merge
  counters too. The list depth for merging is now a counter. tests/compiler_shadow_tests.cpp is gone; the
  merge test and the matrix bypass test no longer read the merge counters (the bypass test's planted
  faults 12-15 were also updated to the current code: 15 of 15 caught).
- **Elsewhere:** the [dialog] redraw timing and thread clocks (vita_platform.cpp), the block-sampling
  build (count_blocks.py --sample and its sampler in stall_watchdog.cpp), the costume screen's diagnostic
  log lines (Square, cursor, battle sides, hook calls; the "CPU character loads in" line stays), the ATRAC
  first-45-s failure log and the 5-s [atrac] decode-ahead tally, the media pipe's contention-test drops
  and reader timing, and draw_prep's unlit-material switch (fixed on).
- **Comments:** the renderer's rewritten whole (shorter, no history); the longest comments in
  codegen_main.cpp, corpus_abi.hpp, runtime.hpp, hle_extension.hpp, hle_media, hle_io, hle_threadman,
  hle_atrac, vita_platform, profile.hpp, d012_camera and three natives shortened; misplaced comments left
  over from earlier removals moved or dropped. Comment-only edits were checked with comments stripped.
  About 167 KB and 3,100 lines less source than test 326. The rest of the comment pass is still to do.
- Checked: every changed Vita file compiles (-O3); the renderer's switch folding compared function by
  function with the old code compiled with the switches as constants (only the expected functions differ);
  the PC tests that build pass (merge draws, GE versions, GXM geometry, held depth, texture decode and the
  rest; savedata needs keys, loop_locals and the host-check targets failed the same way before); the
  matrix bypass test passes with 15 of 15 faults caught.
- A REGENERATION (the natives' test files changed).

## Test 326 (the key prefetch kept, always on)

- **Comment cleanup, continued** (after 326 was packaged; goes into the next build): vita scripts and lists,
  build.sh, vita.cmake and port-src's d012_camera.cpp rewritten in plain language. apply_hot_natives.py also
  lost two dead parts: the removal of test 66's old inserts (every regeneration starts from a fresh folder)
  and the local-context copy (its list has been empty since test 205); its output on a generated tree is
  byte-for-byte the same. Every other file: comments only (compared with comments stripped).
- Then every comment outside the renderer that cited tests, the reviewer or past sessions was rewritten
  (port-src, PortableKit's host, include, src, tools and tests, the natives' tests): what the code does and
  why, with history left here. One-line pointers to CHANGELOG remain where they stop a failed idea being
  retried (gen_env.sh). The renderer (PortableKit/host/gpu) is left as it is until it's handed over.
  Comments only (checked with comments stripped), except apply_hot_natives.py above.

- natives/d012_native_089B1994.hpp prefetches the next channel's keys at its cursor every time; the switch
  `d012_anim_keys` is gone.
- Measuring removed: the lower left corner tap (vita_platform.cpp is back to test 324's), the per-second
  reports (back to every 5 s), the setting on the [pmu] lines, and the 0x089B1994 slot in
  pmu_functions.txt.
- Checked: difftest against the generated code on test 319's three states, 0 differ; compiles for the Vita.
- A REGENERATION.

## Test 325's result

Log 4c92579c. Replay 17 three times: twice with the key prefetch off, once on. (Taps at 204-211 s switched
it a few times on the results screen; nothing was measured there.) Each run: about 15 s of intro, 127 s of
fight, then the results screen. The runs line up second for second (best offset 0 s by calls a frame).

- **Second off run against the on run (the rule)**: 136 matched seconds. On used fewer cycles a frame in
  102 (75%), median -2.75%, total -2.9%. Passes: kept.
- First off run against the on run: on lower in 108 of 136 (79%), median -2.9%.
- The two off runs against each other, as a check of the noise: lower in 70 of 136 (51%), median -0.3%.
- Where both runs had the same calls a frame within 0.5 (57 seconds), on was lower in 50, median -2.6%.

## Test 325 (the key prefetch re-measured: Replay 17 once off, once on)

- **Why**: test 324's Replay 17 windows weren't comparable (see its result). The user's design: play the
  replay twice, once with the key prefetch off and once on, and compare the same moments.
- **What**: PortableKit/host/bench/pmu.cpp reports every second instead of every 5 s and prints the setting
  on the [pmu] and [pmu-fn] lines. The key prefetch starts off; a tap in the touch screen's lower left corner
  (160 x 136 pixels) switches it and logs "[anim-keys] key prefetch on/off"
  (PortableKit/host/platform/vita_platform.cpp). Nothing else changes.
- **The rule (fixed before the test)**: the two runs are lined up by the battle overlay's install time, then
  shifted by up to 3 s to whichever offset best matches 0x089B1994's calls a frame (the workload, which the
  prefetch doesn't change). Matched seconds are pairs, leaving out each run's first 5 s. The key prefetch
  stays if 0x089B1994 has fewer cycles a frame in at least two thirds of the pairs and the median difference
  is at least 1% lower. Otherwise it comes out. The map already passed in test 324. Either way the switch,
  the slot and the per-second reporting come out afterwards.
- Not a regeneration.

## Test 324's result

Log d5e6998e: the world map (69-254 s, running and dodging through the forest), then Replay 17 (262 s on).

- **Map**: with the key prefetch on, 0x089B1994 used fewer cycles a frame in 13 of 18 window pairs, median
  -5.7%. Passes. Its data stall share dropped from about 19% to 13% in every pair.
- **Replay 17**: on was higher in 10 of 16 pairs, median +25%. Fails the rule as written. But the windows
  weren't comparable: the animation's calls a frame swing from 2 to 63 between 5-s windows of the replay,
  and the "on" windows happened to hold more work. The data stall share dropped from about 19% to 13% there
  too. The rule compared cycles a frame between neighbouring windows, which works where the load is steady
  (the map) and not in a replay. The user chose a re-test (325) over removing it.
- **Frame rate**: the user saw small dips running and dodging through the forest as leaves come up, not
  really felt, otherwise around 30. On the map the game thread needs 32-35 ms a frame against 33.3, with
  single frames of 45-50 ms; the seconds with them show 28-29 fps.

## Test 324 (animation: the next channel's keys prefetched, measured; cleanup)

Made on test 323 with its capture points removed.

- **Why**: the animation evaluator (0x089B1994) spends much of its time waiting on memory. It already
  prefetches the next channel's bone (test 217). A channel takes over a thousand cycles on the Vita (about
  1.2-1.3 M cycles a frame for about 1,100 channels), so one channel ahead is early enough; what isn't
  prefetched is each channel's keys, read at a random place per channel. Test 275 prefetched the first 64
  bytes of the next channel's key array, but the key search starts at the channel's cursor, which in a long
  clip is far from the start. This prefetches the two lines at the cursor instead.
- **What**: natives/d012_native_089B1994.hpp, with `d012_anim_keys` set, prefetches the next channel's keys
  at keys + cursor (two 32-byte lines). PortableKit/host/bench/pmu.cpp flips `d012_anim_keys` after every
  5-second report and prints it on the [pmu] and [pmu-fn] lines; [pmu-fn] now also prints cycles a frame.
  Slot: 0x089B1994.
- **The rule (fixed before the test)**: windows paired with their neighbour, 0x089B1994's cycles a frame
  compared (cycles a call can't be used: it hands calls back). Keep the key prefetch if, on the world map,
  it's lower in at least two thirds of the pairs and the median paired difference is at least 1% lower, and
  in Replay 17 the median isn't more than 1% higher. Otherwise it goes. Either way the switch and the slot
  come out afterwards.
- **Checked**: difftest with the new code against the generated code on test 319's three map states:
  0 differences.
- **Cleanup in the animation code** (no change to what it computes):
  - Removed the old single-key and slerp paths (`evaluate_single_key`, `slerp_keys`, and the slerp hook
    make_evaluate.py added to the extracted statements). They only ran with mask bits that have been off
    since test 270, and evaluate_native already covers them.
  - Removed the leftover measuring switches and counters: `d012_fast_on`, `d012_prefetch_on`,
    `d012_fast_mask` (the volume loop's prefetch is now always on, as it already was), `d012_anim_counts`,
    `d012_layer_counts` and the [anim] log line.
  - evaluate_channel split into evaluate_native and evaluate_statements, so tests can compare the two
    directly. tests/single_key_test.cpp, statements_compare_test.cpp and statements_native_test.cpp
    deleted (they tested the removed paths or were one-off checks from test 224).
  - Checked: tests/native_eval_test.cpp, seeds 1-3, 30,000 cases each, 0 differ; its three planted faults
    caught. tri, ground, lookup, points, collision, GU state and model tests: 0 differ. Volume test on the
    PC and under qemu-arm (NEON): 0 differ, the planted fault caught. All 15 hooked units compile for the
    Vita at -O3.
- **Comments** in the hand-written functions (vita/natives/*.hpp) rewritten in plain language; test numbers
  and history are left to this file. The rest of the tree follows in later builds.
  A script compares each file with comments stripped against the previous version; only the files listed
  above changed code.
- A REGENERATION.

## Test 323's result

Logs and states from the map and Replay 17 (the user did the GPU recording in Replay 17).

- **The states**: 64 MB each (not 24 as written), and each held the game for about 10 s, not 1 s.
- **GPU, Replay 17**: about 30 ms of GPU work a frame, so the GPU sets the pace there. The HUD's own scene
  costs about 8 ms. In it, the gauges' masks (2D quads of up to a third of the screen, colour masked, writing
  depth, alpha-tested on one opaque texel of a mostly clear atlas) cover 1.5-2 million pixels a frame. The
  sparks were not a visible GPU cost. A renderer change (gpu/gxm_renderer.cpp footprint_opaque: the opaque
  path widened from whole textures to the texels a 2D draw samples; host test gpu/tests/footprint_test.sh,
  four planted faults caught) is written and held back: the user is wary of renderer changes until the
  renderer is handed over. Not in a build.
- **The sparks callback (0x0884CF64)**: both captured calls did the triangle test (native since test 313)
  and left; no sparks made. The emitter runs only on a hit: its rewrite is dropped.
- **PC profiles** (sampled, difftest --time from the states; a local difftest copy restores only the pages a
  run changed):
  - 0x0880EA20 (swing bones): 8 us a call on the PC, all in the hand-written swing code, spread over
    update, along, aim_local, limit_local, angle, body_local (8-15% each). No single hot path.
  - 0x0883AF80: mostly in two natives already written (0x0889CF04 22%, 0x088976E4 16%); the generated code
    left is spread thin.
  - 0x08B37604 (battle overlay update): 14-22 us a call, spread over many small functions and the calls
    between them; no function over 5%.
- **Swing bones' unused work**: none that can go exactly. Both callers (0x08806178, 0x088281C0) run it for
  every character each frame without a visibility test, and the node positions it writes are read the next
  frame: skipping it for an unseen character changes its hair and cloth later.
- Taken out after the results: the capture points (natives/d012_capture_points.hpp deleted, its two natives
  out of apply_hot_natives.py, 0x08B37604 out of capture_functions.txt) and the renderer change (kept locally
  for later, with its test).

## Test 323 (entry states of plan items 1-4, for the PC)

Made on test 322 with its placement taken out (build.sh, vita.cmake as in test 321; make_section_order.py and
hot_order.txt deleted).

- **What**: the plan's items 1-4 together (the user). Each needs real entry states to be profiled and replayed on
  the PC before anything is written: two calls each of 0x0880EA20 (swing bones; calls 3,000 and 9,000),
  0x0883AF80 (2,000 and 6,000), 0x0884CF64 (the wall-contact callback; 3,000 and 9,000), written as
  ux0:data/D012/state_<address>_<n>.bin. natives/d012_capture_points.hpp (new): capture_at and two natives
  that only capture and decline (the generated code runs as before). 0x08B37604 (battle overlay) through
  capture_functions.txt (calls 1,000 and 3,000 of each scene, up to six).
- Each file is 24 MB and holds the game for about a second while it is written: up to 12 short hitches.
  The files hold game memory: kept local, never distributed.
- **The sparks on the GPU** (the user: do the spark work whole, CPU and GPU, in one go). The callback's rewrite
  makes the same draws, so it only helps the game thread. Whether the GPU's battle time goes to effect draws is
  read with what the renderer already has: the GPU profile (lower right corner: each scene's GPU time, the
  batches covering most pixels) and the draw log (right edge: three frames' draws, each with its state).
  Test 273's battle profile had one scene of 445 batches from 446 draws, 413 blended, 0.011 million pixels
  and 3.3 ms (306 ns a pixel): many tiny blended draws costing by their number, not their pixels. If the
  sparks are those, they are merged in the renderer (what breaks them apart is read from the draw log; the
  earlier batch census, tests 112-113, found programs and textures, not transforms, breaking battle batches).
- Nothing else changes in what runs. The capture points are removed in the next build.
- A REGENERATION.

## Test 322's result (log a818ee6d): the code placement fails its rule; taken out

- The build linked and ran (the ordering file accepted).
- The world map (115-144 s, 30 s: 6 windows, not the two minutes asked): instruction-cache stalls median 14.4%
  (13.6-14.9) against test 321's "skip on" windows' 15.1% (14.1-15.2): 0.7 points lower, the rule asked for
  1.5. Cycles a frame 13.66 M against 13.90 M (not higher). The fps: min 28.3, 5% 28.4, median 29.8.
- The run then had three battle stretches (187-232, 248-313, 731-791 s): 9.7-10.7 M cycles a frame, the
  instruction-cache stalls 16.0-16.7%; test 321's Replay 17 (a different fight, 12.9 M cycles) had 15.4%: not
  comparable.
- Replay 17 (1,576-1,753 s; first missed, the first analysis read only three of the six battle-overlay
  stretches): instruction-cache stalls 15.6% against test 321's 15.4%; 12.80 M cycles a frame against 12.88 M;
  fps min 17.4, 5% 25.1, median 29.9, mean 28.86 (321: 17.4, 24.2, 29.9, 28.87). No gain there either.
- The other stretches (187-232, 248-313, 731-791, 858-1,281 s) are fights on lighter stages (the user): 30 fps
  median, the game thread 24-26 ms; no earlier log of them.
- By the rule: taken out (build.sh's -ffunction-sections and the make_section_order.py step,
  port-src/port/vita/vita.cmake's --section-ordering-file, vita/make_section_order.py, vita/hot_order.txt). The
  map sample was short, so the result is weak either way; recorded so it can be tried again with a longer run.

## Test 322 (the most used code placed together, for the instruction cache)

Made on test 321.

- **Why**: on the world map 14-15% of the game thread's cycles are instruction-cache stalls in every log
  (0b51de1b, 2a406b34, 257c0b84, e39346e0, 73044f96), slow windows or not; the game's code and the natives are
  spread over megabytes, and a frame runs from many places in them (the [hot] lines: 76 functions above 0.1%
  of the samples). The slow stretch the user saw (near the gates: an info panel, the gate's lights, a dodge's
  light effects, sand) is game-thread work spread thin over the draw setup (0x089A12FC, the GU library's
  command writer), vector transforms, culling and an effect dispatch, each 1-3%: no one function to rewrite.
- **Where code sits** (no change to what runs):
  - build.sh compiles every unit with -ffunction-sections (CMAKE_CXX_FLAGS: every unit compiles once) and runs
    vita/make_section_order.py (new) before CMake: it finds each address of vita/hot_order.txt (new: the 76
    functions at 0.1% or more of the [hot] samples in logs 73044f96, e13848fd, 257c0b84, most used first) by
    the generated code's register_function line and writes build/section_order.ld: the natives
    (.text._ZN4d012*) first, then each hot unit's functions (by name pattern: the unit, its _entry and
    _measured).
  - port-src/port/vita/vita.cmake passes it to the linker (--section-ordering-file, VitaSDK ld 2.46.1).
  - Checked here: the VitaSDK links a small program with this very file (the listed sections first, the rest
    after) and vita-elf-create converts it; the generated units and pmu.cpp compile with -ffunction-sections;
    the script finds all 76 addresses in the local generated code. The full link only happens in the user's
    build: a mistake there stops the build, it cannot change the game.
  - The overlay corpora built as their own modules (over 1 MiB: the battle overlay) are not reordered.
- **Rule, set before the test**: against test 321's "skip on" windows on the map (instruction-cache stalls
  15.1%, 14.1-15.2; 13.90 M cycles a frame): kept if this build's map windows have their median instruction-cache
  stall share at least 1.5 points lower and cycles a frame not higher in the median. Otherwise taken out.
- **Taken out** (test 321 read): d012_layer_skip, pmu.cpp's flip and labels, 0x089B1994's slot; the skip is
  always on.
- A REGENERATION, and every unit compiles again (new compile flag).

## Test 321's result (log 73044f96): the zero-weight layer skip kept

- [pmu-fn] 0x089B1994, cycles a frame in paired windows (on, off):
  - the world map (97-288 s): lower with the skip on in 16 of 19 pairs; medians 1,279k on, 1,322k off; median
    pair difference -52k cycles a frame (about 0.4% of the frame);
  - Replay 17 (336 s on): lower in 16 of 17; medians 460k on, 882k off; median pair difference -417k (about
    3.2% of the frame).
  - The rule (two thirds of the pairs) is met in both: kept.
- Frame rates by window (each second assigned to the window it fell in):
  - the map, skip on 95 s: min 27.9, 5% 28.2, median 29.2, mean 29.20; off 94 s: min 26.4, 5% 27.1, median
    28.9, mean 28.83;
  - Replay 17, on 83 s: min 21.2, 5% 25.4, median 30.0; off 87 s: min 17.4, 5% 24.0, median 29.8.
  The whole run's map minimum (26.4) is an "off" window's.
- Next build: the switch (d012_layer_skip), its labels and the slot come out; the skip stays on.

## Test 321 (the zero-weight layer skip, check out, measured in alternating windows)

Made on test 320.

- **Test 320's result** (log e13848fd): [anim] on the map 8-18 zero-weight layers a frame (1,400-3,100
  channels skipped, against about 1,100 evaluated), in Replay 17 9-23 (1,400-3,800); check failures 0 in every
  report (about 9 minutes). Frame rates against tests 312-318 (seconds after each scene's first 6 s):
  the map min 26.8 fps (24.9-26.3 before), 5% 27.8 (26.6-27.8), median 29.5 (28.7-29.0), but 55 s of map
  only; Replay 17 min 17.4 (the same render-bound moment in every run), 5% 26.2 (23.2-25.5), the game
  thread's median 28.3 ms (31.0-32.6). The check still read every skipped channel's head, which costs less
  than the loop it replaced.
- **The check is out** (natives/d012_native_089B1994.hpp): a zero-weight layer's call leaves at once.
- **Measured**: d012_layer_skip (weak; defined in pmu.cpp, which flips it after every report) switches the
  skip; the [pmu] and [pmu-fn] lines say "layer skip on/off". pmu_functions.txt: 0x089B1994. It calls into
  the game through the runtime (0x089B9150, 0x08935828), so cycles a call are not comparable when a call
  hands back (test 315): the rule compares its cycles a frame.
- **Rule, set before the test**: adjacent windows on the map paired (on, off). Kept if 0x089B1994's cycles a
  frame (calls a frame times cycles a call) are lower with the skip on in at least two thirds of the pairs.
  Otherwise taken out.
- Checked: difftest on test 319's three states against the generated code: 0 differ (call 3, the zero-weight
  layer: about 0.4 us against 2.1 us best); tests/model_test.sh seed 5, 4,000 cases: 0 differ. VitaSDK -O3:
  unit 0107 and pmu.cpp compile.
- A REGENERATION.

## Test 320 (animation layers at zero weight skipped whole, check on)

Made on test 319.

- **Test 319's states** (D012.zip: three calls of 0x089B1994 on the map, at 111, 137 and 161 s), replayed on
  the PC (difftest, the main and battle corpora with every rewrite, against the generated code: 0 differ):
  - call 1: blend mode 0, 160 channels on 65 bones, evaluated (about 9 us on the PC);
  - call 2: blend mode 1, 195 channels, none evaluated, each updating its bone's slots (about 3 us);
  - call 3: blend mode 0, 163 channels, none evaluated: the layer's default weight is 0, so every channel is
    skipped, but the loop still reads each record and its bone (about 2 us on the PC; on the Vita the bones
    are scattered 256-byte records: a cache miss each).
  So a large share of the calls are layers fading in or out at weight 0, walked channel by channel for
  nothing.
- **natives/d012_native_089B1994.hpp**: in blend mode 0, without flag 0x1000, with the default weight +-0
  (c.eq.s), every channel is skipped (a bone not yet written gets the default weight, 0, and the zero-weight
  check skips it; a bone already written is skipped because flag 0x1000 is clear) and a skipped channel in
  mode 0 writes nothing: the call leaves as the loop's end would (v0 = v1 = the count), without the loop.
- **The check is on** (kZeroLayerCheck): when the shortcut applies, the heads are still read as the loop
  would, and a channel that would not be skipped is counted and the loop runs as before: the game is
  unaffected either way. [anim] gives the zero-weight layers a frame, their channels, and the check's
  failures (a total from the start).
- **Checked on the PC**: difftest against the generated code on test 319's three states, with the check and
  without it: 0 differ; call 3 without the check 0.6 us against 3.0 us (the generated code) and 1.7 us (the
  hand-written loop). tests/model_test.sh seed 3, 4,000 cases: 0 differ. VitaSDK -O3: unit 0107 and pmu.cpp
  compile. The capture is out.
- A REGENERATION (the natives changed).

## Test 319 (three animation states captured for the PC)

Made on test 318.

- **Test 318's result** (log e39346e0), the world map:
  - [anim]: about 1,081 channels a frame (578-1,144), only 16 slerps a frame reaching asinf and sinf (8-34;
    15 of them the second asinf too). Test 222's 274 slerps a frame were channels of the slerp type; most of
    them take the "nearly the same key" lerp and never reach the library.
  - [math-bench]: asinf 7,915 ns a call, sinf 625 ns (about 3,500 and 280 cycles). The asinf figure is not to
    be trusted: newlib's __ieee754_asinf is about 70 VFP instructions with a hardware square root (vitasdk
    libm.a), and the bench timed wall-clock time once during boot, when the loading threads share the core.
  - Either way the slerp's library calls are small: at the measured figures about 0.28 ms a frame
    (31 asinf, 48 sinf), at the likely ones about 0.05 ms, against 0x089B1994's 8.9% of the game thread's time
    ([hot], median). Not where the animation's time goes.
- **On the PC, ARM instructions a channel** (tests/anim_bench.cpp for cortex-a9 -O3, counted under qemu): a
  single key 257, a slerp 900, a lerp 465. The map's mix gives about 400 a channel, about 430,000 a frame, which
  at the measured IPC (0.62) explains roughly half of 0x089B1994's time: the rest is outside the channel
  evaluation (the loop over records, the bones, the key search) or in memory the bench keeps cached.
- **Captured** (natives/d012_native_089B1994.hpp): the entry state of calls 15,000, 30,000 and 45,000 of
  0x089B1994 (about 30, 60 and 90 s into the map), as ux0:data/D012/state_089B1994_N.bin (24 MB each; each
  holds the game for about a second while it is written). With them the whole call is profiled on the PC with
  the map's real channels.
- **Out** (read): [math-bench] and the slerp counts in [anim].
- VitaSDK -O3: unit 0107 and pmu.cpp compile. A REGENERATION (the natives changed).

## Test 318 (the animation's slerp: what its library calls cost on the Vita)

Made on test 317.

- **Why**: the map's slow seconds are the ones with more characters animating (PLAN_CORES item 4, from the
  [hot] lines of logs 0b51de1b, 5bc53868, 2a406b34). 0x089B1994, hand-written, takes about 3.9-4.8 ms of a map
  frame; on the Vita a channel averages about 1,400 cycles against 230-770 x86 instructions on the PC. In
  the Vita build its only calls are the slerp's asinf (up to two) and sinf (three), newlib's, which the
  generated code's VFPU emulation also uses. Their cost on the Vita was never measured.
- **[math-bench]** (PortableKit/host/bench/pmu.cpp): once, at the first flip, on the game thread: 100,000
  calls each of asinf (arguments 0-1) and sinf (0-pi/2) against an empty loop of the same shape, timed with
  sceKernelGetProcessTimeWide; ns and cycles a call. Runs with or without the PMU plugin. About 0.1-0.2 s at
  boot.
- **[anim]** now also gives the slerps a frame that reach asinf and sinf, and how many of them take the second
  asinf (natives/d012_native_089B1994.hpp, counts 6 and 7). With the two, the calls' share of the
  evaluation's time follows.
- **Out** (test 317's measurement read): d012_ray_counts and the [ray-count] line.
- Checked: collision_test x86 -O2 seed 6 (9,000): 0 differ; VitaSDK -O3: units 0037 and 0107, pmu.cpp with and
  without the plugin compile.
- Not a change to the game's behaviour. A REGENERATION (the natives changed).

## Test 317's result (log 257c0b84): neither cells nor repeats; the faces themselves

- [ray-count], medians (range):
  - the world map (82-134 s): 24.6 calls a frame; a call: 1.9 cells in its box (1.7-40), 1.7 past the box
    test, 42.7 list entries, 42.7 faces tested, 2.8 of them repeats; 9.5% of calls hit;
  - Replay 17 (141-309 s): 13.6 calls a frame; a call: 1.6 cells, 1.5 past the box test, 166 list entries
    (65-290), 115 faces tested (31-268), 1.8 repeats; 3% hit.
- So a call's box covers one or two cells, and skipping cells or repeated faces would save little (repeats
  are 2-6% of the faces). The cost is the face test itself, run on 40-270 faces a call of which almost none
  are hit: about 300 cycles a face (test 316: 38k cycles a call in the replay), with three vertices read
  from three places each time.
- What could cut it: reject a face from its stored plane (the normal and offset the sphere test reads, one
  read) when the ray's start and its end at the best distance so far are both clearly on one side, before
  reading its vertices. Exact only if that never rejects a face the full test would hit closer than the best,
  so it needs a margin and a check that runs the full test on every rejected face and counts any it would
  have hit. The user: no.

## Test 317 (what the ray test does a call, counted)

Made on test 316.

- **Test 316's result** (log 2a406b34), [pmu-fn] 0x0889BEB0 (the slot's own 2,000-2,500 cycles a call
  included):
  - the world map (59-402 s): 24 calls a frame (not test 297's 71), 2.5% of the frame (about 2.1% without
    the slot), 32% stalled on data, about 14,900 cycles and 6,700 instructions a call;
  - Replay 17 (409-702 s): 13.4 calls a frame, 4.2% of the frame (0.3-8.0%), 30% stalled, about 37,800 cycles
    and 19,300 instructions a call.
  - So the hand-written ray test is now 2-4% of the frame and mostly computation (about 70% not stalled), and
    a call does far more work in battle than on the map.
- **What decides how to make it cheaper** is where a call's work goes: it tests every cell of the ray's box
  (y, x, z) with the box test, and every face of the cells it passes. A long ray across a wide box tests
  many cells its line never touches; a face in several cells is tested once in each (the same result each
  time, which cannot change the nearest hit: skipping repeats would give the same answer).
- **Counted** (natives/d012_native_collision.hpp, d012_ray_counts; pmu.cpp prints and clears them every
  report as [ray-count]): calls a frame, and a call's cells in its box, cells past the box test, list
  entries, faces tested, faces tested before in the same call (up to 64 remembered), calls stopping at the
  first hit, calls with a hit. Includes the final ray of 0x0889CF04 (the same query).
- **pmu_functions.txt**: 0x0889BEB0 out (measured). No slots.
- Checked: collision_test.sh x86 -O2 seed 5, 20,000: 0 differ. VitaSDK -O3: the unit compiles.
- A REGENERATION.

## Test 316 (the hand-written ray test measured on the Vita)

Made on test 315.

- **Where 0x08A64400's time goes now** (on the PC): its states 1, 2, 4 and 5 from test 297 replayed under
  callgrind with every current rewrite (the main and battle corpora at -O2 as one difftest library; valgrind
  needs GLIBC_TUNABLES=glibc.malloc.mmap_threshold=4096:glibc.malloc.arena_max=1, or difftest's allocations run
  out of brk and the replay crashes): about 175k host instructions a call. The largest pieces are our own
  natives: the ray test 0x0889BEB0 21% (about 2.3 calls a call, about 15k host instructions each), the ground
  probe 0x08896CBC 5.9%, the ground height 0x088976E4 4.6%. The generated functions after them are 3.6% and
  below each. States 3 and 6 return at once.
- **pmu_functions.txt**: 0x0889BEB0, to get its share of the frame, its data stalls and its cycles a call on the
  Vita before working on it. It is called about 71 times a frame (test 297's count) from everywhere, so the
  slot's own cost, about 2,000-2,500 cycles a call, is about 1.1% of the frame: its figures are read with that
  taken off. Its callees never hand back (it calls nothing in the runtime), so cycles a call hold here.
- **Taken out** (test 315's measurement): d012_tri_on, pmu.cpp's flip and labels, the callback's slot.
- A REGENERATION (the natives and the profiled function list changed).

## Test 315's result (log 5bc53868): kept; the rule's measure was the wrong one

- The callback 0x0884CF64 ran in 21 windows (the first two map stretches), 10 pairs (on, off).
- **Cycles a call (the rule's measure): higher with it on in all 10 pairs** (about 13,500-15,000 on, 8,600-
  10,800 off). But calls a frame were about half with it on (7.8-9.3 against 16-21.6), and the game calls the
  callback the same number of times either way. With it off, the generated 0x08860230 hands back to the
  dispatch loop (at 0x08860000, test 313), and the callback's code is entered again through its slot's wrapper
  when the loop resumes it: each resumption counts as a call. So off, "a call" is a piece of one, and cycles a
  call cannot be compared. (Test 312's 19.6 calls a frame and 9.5k cycles a call had the same fault; the true
  count is nearer 8-9 a frame.)
- **Cycles a frame in the callback** (calls a frame times cycles a call; the resumptions add up): lower with it
  on in 9 of 10 pairs; medians 121k on, 181k off; median pair difference about -50k cycles a frame, about
  0.35% of a 14.2M-cycle frame. The off figure leaves out the dispatch loop's own time between the pieces, so
  the real saving is at least this.
- By the rule as written it would come out; it stays, because the rule measured something the hand-backs
  break and the measure that holds shows a clear gain. Recorded so the decision can be overruled.
- The measuring code is taken out (d012_tri_on, pmu.cpp's flip and labels, the slot). In the next build.

## Test 315 (the triangle test by hand, check out, measured in alternating windows)

Made on test 314.

- **Test 314's result** (log in D012.zip, about 15 minutes, the world map): [tri-check] 0x08860230 254,445
  compared, 0 different, 95 not compared; 0x0886871C 69,652 compared, 0 different, 5 not compared. The check
  now reached the crossing path (the compared count 15 times 313's). So the check is taken out
  (vita/natives/d012_native_tri.hpp: check(), the [tri-check] line, the counters, the capture; the natives no
  longer take a runtime). The zip also held snap_1.bin: the memory snapshot of a lower-left tap (below).
- **Measured**: d012_tri_on (weak in the natives; defined in pmu.cpp) switches both natives; pmu.cpp flips it
  after every 5-second report, and the [pmu] and [pmu-fn] lines say "triangles by hand on/off" for the window
  they cover. pmu_functions.txt: the callback 0x0884CF64 (test 312: about 1.0% of the map's frame, 1.3% with
  its slot, 19.6 calls a frame, about 9.5k cycles a call).
- **Rule, set before the test**: adjacent windows on the map paired (on, off). Kept if 0x0884CF64's cycles a
  call are lower with it on in at least two thirds of the pairs. What it saves is the median pair difference
  times its calls a frame. Otherwise taken out.
- **The memory snapshot tap is gone** (PortableKit/host/kernel/stall_watchdog.cpp/.hpp, vita_platform.cpp): a tap
  in the touch screen's lower left corner wrote 24 MB of game RAM to ux0:data/D012/snap_N.bin, for the costume
  search of tests 225-231, long finished; it also holds up the game while it writes. The rest of the left half
  still swaps the status screen and the game's picture.
- Checked: tri_test.sh x86 -O2 seed 1 (20,000) and -O3 seed 7 (50,000): 0 differ; the natives' entries (half
  the cases) leave v0, the outputs, every VFPU lane, the condition register, sp and the return as the generated
  code, and decline with d012_tri_on 0; planted faults 3, 5, 7, 8 caught. VitaSDK -O3: the two units, pmu.cpp,
  stall_watchdog.cpp and vita_platform.cpp compile.
- A REGENERATION (the natives and the profiled function list changed).

## Test 314 (the triangle test's check carried to the end of every call)

Made on test 313.

- **Test 313's result** (log 3620160b, the world map about five minutes): [tri-check] 0x08860230 17,349
  compared, 0 different, 31,183 not compared; 0x0886871C 13,383 compared, 0 different. No captures.
- **But 64% of 0x08860230's calls were not compared**: the generated code hands back at 0x08860000, inside
  0x0885FE94, where that function crosses into another generated unit; the check took a hand-back as "not
  compared". 0x0885FE94 runs only when both triangles cross the other's plane, so the calls compared were
  mostly the ones that stop early: the intervals, the overlap and its ends (v0 = 1) were hardly checked on the
  Vita. (The PC tests cover them, but the check is there for what they can't.)
- **The check now carries a handed-back call on** (vita/natives/d012_native_tri.hpp): invoke_chained_call
  again from where it stopped, up to 64 rounds, until it returns to ra (each round returns before the next:
  the host stack does not grow). "Not compared" is left only for a call still not back after that.
- Checked: tri_test.sh x86 -O2, 20,000: 0 differ, and the natives' entries through the test's runtime now 0
  handed back (3,342 of 10,000 before); planted faults 2, 5, 7, 8 caught; VitaSDK -O3: both units compile.
- Still no slots. A REGENERATION (the natives changed).

## Test 313 (the wall-contact callback's triangle test by hand, shipped with its check on)

Made on test 312.

- **What the callback 0x0884CF64 does** (read from its code): for a face the sphere test hands it (skipped
  when the face's flag 0x200000 is set, the global at 0x089D6AC8+1232 is not -1, or the object at a1 has
  already seen this face or ten faces), it tests the face's triangles (one or two) against two triangles made
  from four points of the object (+80, +96, +176, +192) with 0x08860230, joins the crossing segments that
  meet within 0.01, orders the segment's ends by distance to the object's segment (0x0886871C), and then
  spawns sparks (0x0884CA90: the random generator at 0x09AFB89C, a particle pool), a mark (0x0884B458 with
  0x0884C5E8) and an effect (0x08896B40 > 0x088A24D4, which allocates). It always returns 0, so the sphere test
  never takes its face as a result.
- **By hand** (vita/natives/d012_native_tri.hpp, new; hooked at their entries, behind "Hand-written
  functions"): 0x08860230, two triangles against each other (each plane against the other's corners, near
  zero snapped to the table at 0x09AF84C0, the intervals on the planes' common line by 0x0885FE94, written
  into it; v0 and the overlap's ends), and 0x0886871C, a segment's nearest point. They only compute and write
  their outputs. The vector helpers they call are done with the library's own VFPU operations on a local
  file, in the same order; mul.s by psprecomp_mul_s. One VFPU file for the whole call, copied in at the entry
  and back at the return, every helper loading and leaving the same registers as the library's, so the VFPU
  and its condition register come out as the generated code leaves them (test 293: later game code may read
  them; a review of the first package found its helpers each used a file of their own and left the VFPU as
  found, which the check did not compare). 0x08860230 runs two to four times a callback. The spawning
  functions stay on the generated code (they change game state: the random generator, the pools).
- **The check is on** (kCheck): every call runs the native into locals, then the generated code (its result
  kept), and compares v0, the words written, every VFPU lane and the condition register. The [tri-check] line (pmu.cpp) gives, from the start, the
  calls compared, different, and not compared (the generated code handed back before its return: a nested
  call at the chain depth limit); the first two differences of each function are captured as
  ux0:data/D012/state_08860230_N.bin / state_0886871C_N.bin. Slower than 312 while it is on (both run).
- **Checked on the PC** (vita/natives/tests/tri_test.sh, new): the generated functions with the vector helpers
  against the natives, bit for bit, on random triangle pairs (apart, crossing, a shared corner or edge, one
  plane, degenerate, a corner within 1e-6 of the other's plane, both orders, fourth lanes 1, random, infinite
  or NaN, the snap table zero or not) and segments (the point on an end, equal ends, before, inside and past):
  - every VFPU lane and the condition register compared too, from a random VFPU at the entry;
  - x86 -O3 seeds 7-9, 50,000 each: 0 differ (about 53% of the triangle pairs cross);
  - ARM (cortex-a9, -O3, qemu) seed 11, 6,000: 0 differ;
  - the natives' entries with the check, through the test's runtime, on half the cases: the generated code's
    result left, the call counted;
  - planted faults, all caught: the line's axis `<` for `<=` (377 of 10,000), the second end's `<` for `<=`
    (113), the first case of 0x0885FE94 dropped (1,960), the plane's offset by VDOT.T for VDOT.Q (50, with
    fourth lanes that reach it), the segment's `<` for `<=` (84), the snap to zero for the table (742), the
    transpose's fourth row not loaded into C030 (seen only in the VFPU), the equality test without its VCMP
    (seen only in the condition register).
  - VitaSDK -O3: both units compile without warnings.
- **pmu_functions.txt**: no slots (nothing is measured in a check build).
- A REGENERATION (new hooks).

## Test 312's result (log 0b51de1b): the callback is most of 0x0884D658

- The world map (41-166 s), [pmu-fn]: 0x08B2D524 2.0% of the frame (17% stalled); 0x0884D658 1.5% (19%);
  the callback 0x0884CF64 1.3% (7% stalled, about 9.5k cycles and 4.8k instructions a call, 19.6 calls a
  frame). Its slot costs about 2,000-2,500 cycles a call, about 0.3% of the frame at 19.6 calls, so the
  callback's own share is about 1.0% and the rest of 0x0884D658 (the generated grid walk and its own code)
  about 0.2-0.5%.
- The replay (176-352 s): 0x08B2D524 0.4%, 0x0884D658 0.1%; the callback not called.
- So the hand-written sphere test taking callbacks is not worth it (at most about 0.2-0.5%). The callback is
  the piece: compute-bound (7% stalled), 36 functions, about 3,000 instructions, on the map only.

## Test 312 (0x0884D658 split: the sphere test's callback measured)

Made on test 311.

- **Test 311's result** (log 2accc820), [pmu-fn]:
  - The world map (139-386 s): 0x08B2D524 2.1% of the frame (17% stalled on data, about 49k cycles a call,
    6 calls a frame); 0x0884D658 inside it 1.5% (20% stalled, about 27k cycles a call, 7.8 calls a frame);
    0x0885436C 0.2%; 0x08ACB208 about 1.8k cycles a call (mostly the slot itself); 0x0884F5D8 not called.
  - Replay 17 (395 s on): 0x08B2D524 0.5%, 0x0884D658 0.2%.
  - So 0x0884D658 is about 70% of 0x08B2D524 on the map, and neither is memory-bound (17-20% stalled).
- **What 0x0884D658 does** (read from its code): 215 instructions of its own; for each entry of a list it
  calls the sphere test (0x088978C4 > 0x0889C708) with a callback, 0x0884CF64 (36 functions, 2,988
  instructions; 0x0884D658 is its only user). The hand-written sphere test declines a query with a callback,
  so these queries run the generated 0x0889C708, with a runtime call per cell, face and vector operation. These
  are test 297's "about 5 of 11 sphere tests a frame with a callback". Its other callees are small, apart from
  0x08899300 (a singleton getter: its large subtree is the one-time set-up).
- **The callback's path in 0x0889C708** (read from its code): a face within the sphere's radius (compared with
  the radius each time, not with the best so far) gets the hit record in the game's frame (sp+80: the face,
  the distance at +4, the list at +8, the point at +12) and the callback (a0 the record, a1 its argument);
  a non-zero answer makes it the result. The cells are culled with the radius only. So which faces reach the
  callback, and in what order, does not depend on its answers: the native sphere test can make the same
  calls (the next step, if the callback is not most of the cost).
- **pmu_functions.txt**: 0x08B2D524 (kept), 0x0884D658 and 0x0884CF64 (the callback). 0x0884D658 minus the
  callback is the grid walk the hand-written sphere test would take over. Out: 0x08ACB208, 0x0885436C,
  0x0884F5D8.
- A REGENERATION (the profiled function list changed).

## Test 311 (0x08B2D524 measured by subtree)

Made on test 310 (its load ahead taken out; the mask-first order kept).

- **The next target, 0x08B2D524** (PLAN_CORES.md item 4: the world map object's method +56, in the battle
  overlay, which is the one installed on the map). Its static subtree is 1,666 functions, about 106,000
  instructions and 314 indirect calls: far too large to rewrite whole. The 1.8% in the plan has no log on
  record, and its data-stall share was never measured, so (the standing rule) it is measured first.
- **pmu_functions.txt**: slots for 0x08B2D524 (total) and its largest pieces by static subtree: 0x08ACB208
  (battle overlay; 1,648 functions, nearly all of it), and in the main program 0x0884F5D8 (1,449 functions,
  92,910 instructions), 0x0885436C (248, 19,641), 0x0884D658 (166, 12,503). Out: 0x0889CF04 (done),
  0x08B37604 and 0x08A64400 (not needed here). Each slot costs about 2,000-2,500 cycles a call; if one of
  these turns out to be called hundreds of times a frame, its figure is mostly the slot's (the rule from
  test 309) and it goes.
- What decides the next step: the share, stall share and cycles a call of each piece; the largest piece small
  enough to write by hand (or split again) is next.
- A REGENERATION (the profiled function list changed).

## Test 310's result (log 6d7cd35c): the load ahead fails its rule and is taken out

- Three stretches with the battle overlay (78-262 s, 268-440 s, 450-626 s), [pmu-fn] 0x0889CF04 in adjacent
  on / off windows, 50 pairs:
  - cycles a call lower with it on in 9 of 16, 10 of 17 and 14 of 17 pairs (33 of 50: just under the two
    thirds the rule asked); median pair difference -1.5%, -2.0%, -10.7%;
  - data stalls a call clearly lower (medians 618 / 1,189, 2,422 / 8,840, 1,203 / 3,219 on / off), but
    instructions a call up by about 1,000-1,400 (the extra loads and requests), which ate most of the gain;
  - the game core's cycles a frame: median pair +1.46, -0.47, -0.17 M (window-to-window noise far larger than
    0x0889CF04's 0.5-1.4% share).
- By the rule set beforehand: taken out (the requests, d012_collision_ahead, pmu.cpp's flip and labels). The
  mask-before-material order stays: it ran in both kinds of window and only removes reads. Harness after the
  removal: x86 -O3 seed 9, 20,000 queries, 0 differ.
- What it shows: the stalls are real and can be moved, but the whole of 0x0889CF04 is about 1% of the frame,
  so even a clean win here is worth about 0.1%. Not worth another test.

## Test 310 (the collision queries load ahead; measured in alternating windows)

Made on test 309.

- **A second rewrite of 0x0889CF04 was started and dropped.** 0x0889CF04, 0x0889C708 and 0x0889BEB0 have been
  hand-written since test 272 (natives/d012_native_collision.hpp), so test 309's 0.6-2.2% is the native's own
  cost. Found when the new grid search disagreed with the "reference" in its PC test, which was the existing
  native. Its files are deleted (nothing of it shipped).
- **What is left there is memory stalls** (27-42% of its cycles, test 309). natives/d012_native_collision.hpp:
  - in the sphere query's and the ray query's face loops, a cache-line request (pld) for the face record two
    entries on, and for the next face's plane (sphere query) or corners (ray query); the next cell along z
    is requested at each cell;
  - a face's own first word (the mask) is tested before its material is read. Both are only read, so the
    result is the same; a face the mask rejects no longer reads its material.
  - All behind d012_collision_ahead (weak; absent: on).
- **pmu.cpp** flips d012_collision_ahead after every 5-second report; the [pmu] and [pmu-fn] lines say
  "collision load ahead on/off" for the window they cover (the animation's fixed "fast paths" label is out
  of [pmu-fn]).
- **pmu_functions.txt**: 0x0883AF80 and 0x0883B470 out (measured); 0x0889CF04 kept. (0x0889BEB0 has no slot:
  about 71 calls a frame.)
- **Checked on the PC**: tests/collision_test.sh, x86 -O3 seeds 7 and 8, 20,000 queries each (ray, sphere,
  movement): 0 differ. VitaSDK -O3: compiles, 27 pld in the unit with the three natives.
- **Expected size**: at most the stall share of 0x0889CF04 (and of 0x0889BEB0, unmeasured): up to 0.2-0.9%
  of the frame if every stall went, which a pld never achieves. It may show nothing.
- **Rule, set before the test**: adjacent windows on the same scene are paired (on, off). Kept if
  0x0889CF04's cycles a call are lower with load ahead on in at least two thirds of the pairs, its data
  stalls a call lower in the median, and the game core's cycles a frame not higher in the median pair.
  Otherwise the load ahead is taken out.

## Test 309's result (log f8ae34c4)

- [pmu-fn], the world map (86-140 s) and Replay 17 / 20:
  - 0x0889CF04: 3-12 calls a frame; 0.6-1.4% of the map's frame, 1.0-2.2% of the battle's; 27-42% stalled on
    data (memory-bound); 10-50k cycles a call. The largest piece of 0x0883B470 in the battle.
  - 0x08899300 and 0x0881BAA8: **what was measured is the slot itself.** Both are getters of a singleton
    (0x09AEF8D8 and 0x08B63290) made on the first call: about 10-15 instructions a call afterwards; their
    2,100-instruction static subtrees are the one-time set-up (0x08992F6C). The 400-530 instructions and 0.9-1.5k
    cycles "a call" are the slot's own system calls (test 229: about 2,000-2,500 cycles a pair). Up to 157
    calls a frame, so the slots cost up to 0.3 M cycles a frame. Nothing to rewrite there: their slots go.
    (Read wrongly at first as instruction-bound functions worth a rewrite.)
- The user: in Replay 20 the background stopped moving the first time it was played and moved the second time.
  Nothing in the log marks it; not yet known whether a hand-written function or something older is the cause.
  (Test 313: the user places it in the renderer: it showed up first on the renderer's thread. Not followed here.)

## Test 309 (0x0883B470 measured by subtree)

Made on test 308.

- **Test 308's result** (log a1082365), [pmu-fn]:
  - 0x0883AF80: the world map 2.6-3.0% of the frame, 21% stalled on data, about 70k cycles and 27k
    instructions a call, 3-6 calls a frame; the battle 2.4-2.5%, 34-38% stalled, about 165k cycles a call.
  - 0x0883B470 (inside it): the map 1.5-1.7% (24% stalled, about 40k cycles a call); the battle 1.7-1.8% (37-43%
    stalled, about 115k cycles). Most of 0x0883AF80.
  - 0x08832EB8: 0.1-0.2% (9% stalled, 6-7k cycles a call). 0x08832244: under 0.1% (1.7k cycles). Not worth a
    rewrite on their own: their slots are out.
  - (For the overlay's targets: 0x08B37604 13-16% of the map's frame, 9-12% of the battle's; 0x08A64400 inside it
    8-10% and 6-9%.)
- **0x0883B470 split by subtree** (the standing rule): it is 118 functions with indirect calls, too large to
  rewrite whole. Slots for its three largest direct callees: 0x08899300 (48 functions, 2,155 instructions),
  0x0889CF04 (22, 2,134), 0x0881BAA8 (52, 2,107). Collision 0x0889BEB0 (plan.md's item, 12 functions) has no
  slot: called about 71 times a frame (test 229), a slot would cost more than it does; it is in what the three
  leave of 0x0883B470. The ground query 0x088976E4 inside it is already by hand.

## Test 308 (0x0883AF80 measured by subtree; the core-3 code out; audio decoding checked)

Made on test 307.

- **The core-3 code is out** (see test 307's result below): the game as in test 304 plus the points kept.
- **Audio decoding is already off core 0**: the user asked to move it to core 3, and it has been there since
  test 192 (decoded ahead on the system core, priority 0x61). The [atrac] lines of tests 303 and 307: 0 frames
  decoded on the game thread; the game waited 0-1.25 ms a second for the decoder (0.04 ms a frame at most).
  Nothing left to move. (The 1.2% in PLAN_CORES.md is test 267's sampled time, which counted that waiting.)
- **0x0883AF80 split by subtree** (PLAN_CORES.md item 4; the standing rule: a target's pieces measured before
  they are rewritten): [pmu-fn] slots for 0x0883AF80 (total) and its three largest direct callees, 0x0883B470
  (118 functions, 6,703 instructions; collision 0x0889BEB0 and the ground query 0x088976E4 are inside it),
  0x08832EB8 (24, 1,233) and 0x08832244 (6, 173). Each slot costs about 2,000-2,500 cycles a call, so this
  build's frame is a little slower.

## Test 307's result (log f2c33f58): swing bones stay on core 0; the core-3 code is taken out

- The game core with "Second core: swing bones" on: 16.1-16.9 M cycles a frame on the world map, against 14.2
  with it off in test 306 (the user did not switch it this time: "no go").
- What changed from 306 ([defer]): the copy routines no longer joined (0; about 4,500 passed in every 5 s). But
  core 3 took 2.0 ms a call (306: 1.3 ms; the one-block cache did not help, and core 3 is shared with audio
  and file I/O), so at the first join a frame (0x08882530, about 125 in 5 s) and at system calls the game
  thread waited a median 3.5-4 ms, about 0.6 s in every 5 s. Five calls a frame at 2 ms each do not fit in the
  time before the game reads their results.
- Third failure of moving work to core 3 (280-281, 306, 307): the core is too slow and too shared for work the
  game needs in the same frame. **Taken out**: d012_defer.hpp/.cpp, the worker, the joins (runtime.cpp, the
  labels in apply_hot_natives.py), the setting, defer_test; swing bones' memory access back to the plain form
  (the six captures replay identically against the generated code, difftest --state --abi). Corpus ABI stays
  12. These removals ship with the next test that changes something.

## Test 307 (swing bones on core 3, second try: joins only where needed, a faster run there)

Made on test 306 (its result below). The user: "try it".

- **The copy and fill routines join only when their range holds a block a call out writes.** In 306 the game's
  copy routine right after each swing call joined 599 of 600 calls at once. Now each job carries the blocks its
  controller's calls write (recorded by the controller's first call on the game thread, grown by what later
  calls wrote: counted as "wrote a block not marked"); the host keeps one bit a 256-byte block for the jobs
  out, and a copy or fill routine checks its source and destination against them. The [defer] line counts the
  routines that passed without a join. System calls still join every time (306: 1-5 in 5 s).
- **The run on core 3 looks up a block only when it leaves the last one** (one compare on most accesses
  instead of a hash lookup): in 306 core 3 took 1.3 ms a call, slower than the game thread.
- Everything else as 306: the copy at the call, the order of the jobs, the five join labels, a system call
  joining, a swing call on the game thread joining first.
- **Checked on the PC** (defer_test.sh, the six swing captures, -O2 and -O3): two calls out, then one join,
  memory byte for byte as two calls on the game thread; while they are out a copy routine's range elsewhere
  passes and one over the nodes joins. The captures replay identically with the setting off (difftest).
- The decision rule as in 306: it stays on if, at the usual spot on the world map, the game core's median cycles
  a frame in each "on" window are below the "off" window's.

## Test 306's result (log e70de518)

- "Second core: swing bones" on / off / on (world map): the game core 17.1 / 14.2 / 17.1 M cycles a frame
  (on: 16.7-17.4, off: 13.8-14.4). **Slower by about 3 M cycles a frame (20%): the rule fails.**
- Why ([defer]): 599 of 600 calls were joined at once by the native copy or fill routine, which the game calls
  right after each swing call; so the game thread waited for core 3 almost every call (median 620 us, about
  0.8 s in every 5 s). Core 3 took 1.3 ms a call (the copy's lookups on every access), slower than the game
  thread's own run; the copy added 0.1 ms a call. Core 0 read 98% because it spun at the joins; core 3 rose to
  70%. The same failure as tests 280-281: the work came back to core 0 almost at once.
- Test 305's watch had found no early touch because a copy routine's range never overlapped swing's data;
  joining at every copy was too broad. A join only on overlap, and a faster run on core 3, could change this:
  not pursued without the user's word.

## Test 306 (swing bones on core 3, measured on / off / on; the watch out)

Made on test 305. Corpus ABI 12. A REGENERATION.

- **Test 305's result** (log 953262f1), the world map and Replay 17. The watch made the game run at 7-9 fps (every
  guest access went out to a function while a window was open, most of each frame): a measuring tool far too
  heavy; its times are stretched with it, its counts are not.
  - 15,575 swing calls were run again on core 3 from a copy taken at the call: **0 different**. 341 of them (2%)
    read one word outside the copy, always 0x089C6D50.
  - The first touch of swing's results came once a frame, 40-50% of a frame after the frame's last swing call
    (in this build about 45-50 ms of a 120-130 ms frame, in the battle 39 of 60): always a load of a bone matrix
    (a few of nodes), never a store; never the random seed. Where: after a call through a register returned, at
    0x08882530 (5,488 of 5,562 windows), 0x088411B4 (69), 0x089B472C, 0x0886A428 (2 each), 0x0886AD18 (1).
  - The first system call in a window (sceKernelDcacheWritebackRange mostly, sceKernelWaitSema,
    sceAtracDecodeData) came about 80% of the way to the first touch.
  - Core 3 took 1.2 ms a call there (0.4 ms in the battle), the copy 0.1 ms; five calls a frame on the map fit
    well inside the time before the first touch.
- **The memory watch is out** again (corpus_abi.hpp, runtime.cpp, the generator, gen_env.sh; ABI 12 so no
  corpus of 11 loads).
- **Swing bones on core 3** (vita/natives/d012_defer.hpp, d012_native_swing.hpp; port-src/port/host/
  d012_defer.cpp), with **"Second core: swing bones"** on the Developer page (on at every start) for the
  on / off / on:
  - a call takes a copy of the blocks its controller's calls read (learned by the controller's first call, run on
    the game thread; a block a later call read outside the copy is added) and goes to the worker on core 3; the
    game thread goes on at once;
  - the worker runs the calls in the order sent, each from its copy with the results of the calls before it put
    in first (the random seed, the nodes when two calls of a controller come before a join), and writes into the
    copy;
  - the game thread joins (waits for the worker, then copies the results into memory, in order): at every
    system call and in the native copy and fill routines; right after the five return points above (the labels
    in the generated code, vita/apply_hot_natives.py, JOINS); before any swing call it runs itself (the
    controller's first, one left to the generated code, the setting off);
  - 0x0880EA20 returns nothing its callers read: the registers and the VFPU are left as the call found them;
  - a call whose run on core 3 gives up (the hand-written code hands back; 0 of 15,575 in 305) is lost for that
    frame and counted.
  - The log's [defer] line every 5 s: calls sent and run on the game thread, the joins by place, how long the
    game thread waited at them, core 3's time a call, the copy's, reads and writes outside the copy.
- **Checked on the PC** (vita/natives/tests/defer_test.sh, the six swing captures, -O2 and -O3): two calls sent to
  core 3 one after the other with no join between, then one join, leave memory byte for byte as two calls on the
  game thread do. A planted fault (the earlier call's results not passed to the next) shows as different. The
  captures replay identically against the generated code with the setting off (difftest --state --abi).
- The decision rule, fixed now: it stays on if, at the usual spot on the world map, the game core's median cycles
  a frame in each "on" window are below the "off" window's. Otherwise it stays in the build switched off and the
  next test looks at why ([defer]'s wait times first).

## Test 305 (swing bones on core 3: the check first; the points kept)

Made on test 304. Corpus ABI 11. A REGENERATION.

- **Test 304's result** (log 4a4b4801), the world map at the usual spot, "Hand-written: points" on, off, on: the
  game core's median 14.25 / 14.45 / 14.29 M cycles a frame; 29.0 / 28.5 / 28.8 fps. The rule holds (both "on"
  windows below "off"): 0x08831994 by hand stays on, about 0.18 M cycles a frame (1.3%). Its setting is taken
  out; it follows "Hand-written functions".
- **Moving swing bones (0x0880EA20) to core 3, checked before it is done** (the user: cores 1 and 2 at about
  70%, core 3 at about 50%, core 0 at 98%). A deferred call has two conditions: what it reads must be what it
  would have read at the call, and the game's code must not touch what it writes before it is finished. This
  test measures both without changing what the game does:
  - the game thread runs every call as before (its result is the game's) and records the 256-byte blocks the
    call touches; the same call then runs again on core 3 (a worker thread, priority below audio and file I/O)
    from a copy of the blocks the same controller's last two calls touched, taken before the game thread's run,
    and the worker compares what it wrote with the game thread's result, byte for byte; it counts reads and
    writes outside the copy (vita/natives/d012_defer.hpp, the swing side in d012_native_swing.hpp);
  - **a memory watch** (corpus_abi.hpp, PSPRECOMP_AOT_WATCH; port-src/port/host/d012_defer.cpp): every guest
    load and store of the generated code (main program and overlays) and of the hand-written functions checks
    a switch; while a call's written ranges are open, each access is checked against them, and the first one
    the game's code makes closes the window: how long after the call, by which code (the dispatcher's last
    address), loading or storing, and which of swing's data (nodes, tables, flags, gusts, the random seed, bone
    matrices). The first system call in a window is noted too (a deferred call would be waited for there).
    The native copy and fill routines report their ranges to it.
  - The log's [defer-check] lines every 5 s give all of this. The watch costs every access a load and a
    branch, and the game thread's recording run is slower than the plain one: this build's frame times are
    not a measure.
- **Checked on the PC**: the six swing captures replay identically against the generated code (difftest
  --state --abi, swing's memory access rewritten for the copy); vita/natives/tests/defer_test.sh on the same
  captures: the checked run leaves the same memory and registers, the worker's run from the copy gives the same
  bytes with nothing outside the copy, and the watch closes on a load of a node and not on an unrelated load. A
  planted fault (one block left out of the copy) shows as different and outside the copy.
- What comes next depends on the numbers: if the windows are longer than the worker's run, the next test defers
  the calls (the game thread waits only where the watch says the game touches them) and measures it on / off /
  on.

## Test 304 (the points: check out, measured on / off / on)

Made on test 303.

- **Test 303's result** (log 63605e0f): [points-check] compared 106,492 calls of 0x08831994 over the world map
  and Replay 17: 0 different, nothing captured (429 not compared: cut off by the call depth limit). The check
  is taken out (the native's, the [points-check] line and its counters; the PC harness's check build).
- **"Hand-written: points"** (Developer page, on at every start): the rewrite alone, for this test's
  on / off / on; out again once measured.
- The decision rule, fixed in test 303: it stays on if, at the usual spot on the world map, the game core's
  median cycles a frame in each "on" window are below the "off" window's. Otherwise it stays in the build
  switched off, and the next test looks at why.
- Checked again on the PC without the check: points_test.sh, 19,054 cases at -O3, 0 differ; the 40 captured
  states, 0 differences.

## Test 303 (0x08831994 by hand, with its check; 301's switch out)

Made on test 302.

- **Test 301's result** (log 90851d35), the world map at the usual spot, "Hand-written: state setter, lookup"
  on, off, on: the game core 14.27 / 14.71 / 14.37 M cycles a frame; 28.8 / 28.1 / 28.8 fps; the runtime's
  dispatcher entered about 3,637 times a frame with them on against 5,343 off. The rule holds (both "on"
  windows below "off"): both stay on. Their setting is taken out; they follow "Hand-written functions". With
  everything on (log 875c68f6): the map 13.91 M cycles a frame, 29.4 fps; a battle 12.84 M, 30.0 fps.
- **0x08831994 by hand** (vita/natives/d012_native_points.hpp; PLAN_CORES.md item 4, part of the object pass
  0x0883C2E8): an object's points, records of its model placed by bone matrices, for its ten point lists and
  for two points of its own (+256 and +272). Test 287: 2.0% of the frame, 20% of it stalled on the data cache,
  about 30k cycles a call, 10 calls a frame. The whole subtree (24 functions, no indirect calls) is one native;
  the VFPU in a local file with the library's own operations, as swing bones. A list's first call, which
  allocates its record pointers through the game's allocator, is left to the generated code (checked before
  anything is written).
- **It ships with its check on**: every call runs both ways and the generated code's result is kept; v0, v1,
  the VFPU and every word the rewrite wrote are compared. The log's [points-check] line gives the calls
  compared and different since the start; the first two differences are captured as
  ux0:data/D012/state_08831994_N.bin.
- **Checked on the PC** (vita/natives/tests/points_test.sh): random objects, models, record tables, masks,
  bones (the model's own matrix, the identity, bone matrices inside and past the count, no bone set) and lists
  (0-255 records; not allocated with nothing to point at), NaN, infinity and signed zeros: about 80,000 cases
  at -O2 and -O3 on x86, 0 differ (any NaN equal to any NaN, as on the Vita; bit for bit, x86 picks another
  NaN's payload in 519 of 18,998); 7,627 on ARM (Cortex-A9, NEON, -O3, under qemu), 0 differ with NaNs compared
  bit for bit; the allocating call declined every time with nothing written. With the check built in: 9,504
  calls compared, 0 different. 12 planted faults, all caught. The captured states (test 297's six, test 294's
  two) entered at 0x08831994 on the objects found in their RAM, outputs overwritten first: the same result
  both ways, by points_test --state and by difftest --state --abi.
- The decision rule for the measurement (the next test: the check out, a setting for this rewrite alone,
  on / off / on), fixed now: it stays on if, at the usual spot on the world map, the game core's median cycles a frame
  in each "on" window are below the "off" window's.

## Test 302 (one build.bat for every way of getting the source)

Made on test 301. No game code changed.

- **build.bat** is now the package-building one (with line tables), and builds whatever source it finds: a
  package dropped onto it or d012-vita-src.tar.gz beside it; a GitHub release's "Source code (zip)", dropped
  onto it or beside it; or, with no archive, the source folder it sits in (an unzipped release). The game files
  go beside it or in a game folder beside it. The first time, setup-wsl.sh installs the build tools, the VitaSDK
  and FFmpeg, then builds; later runs skip what is done. It still shows the test number first, deletes the old
  VPK first, cleans the build folder when an older test follows a newer one, and copies D012Native.vpk and
  D012Native_lines.elf back beside itself.

## Test 301 (the state setter and the lookup: checks out, measured on / off / on)

Made on test 300.

- **Test 300's result** (log 4687d61c): [check] compared 11,841,853 calls of the state setter 0x089A12FC and
  1,678,876 of the lookup 0x088BF4CC over the world map and Replay 17: 0 different (1,081 and 303 not compared:
  cut off by the call depth limit). Both checks are taken out (the natives, the [check] line and its counters).
  With every call run twice the frame was slower than in 299 (the map at 16.9 M game-core cycles a frame, 24.5
  fps), as a check costs.
- **"Hand-written: state setter, lookup"** (Developer page, on at every start): the two rewrites alone, for
  this test's on / off / on; out again once measured.
- The decision rule, fixed before the test (as in test 299): both stay on if, at the usual spot on the world
  map, the game core's median cycles a frame in each "on" window are below the "off" window's. Otherwise they
  stay in the build switched off, and the next test looks at why.
- README.md: the user's version.

## Test 300 (two more rewrites with their checks; the settings menu cleaned up; the ground queries stay on)

Made on test 299.

- **0x089A12FC by hand** (vita/natives/d012_native_gu_state.hpp; plan.md's "smaller ones"): the graphics
  library's state setter, one GE command for a state number. 2.3% of the game core on the map by the sampler
  for a few instructions of work: the recompiler made each case of its jump table a unit of its own, so every
  call went out to the runtime's dispatcher and back (its cases are seven of test 299's twelve most-entered
  addresses, about 900 entries a frame). The rewrite reads the table from memory as the game does and leaves
  a target it doesn't know to the generated code.
- **0x088BF4CC by hand** (vita/natives/d012_native_lookup.hpp; PLAN_CORES.md item 1, the next piece of
  0x08A64400): an object's value for a key, two binary searches (a word-keyed table at +1496, then a
  halfword-keyed one behind a bitmap at +8). The largest piece of 0x08A64400 still generated after the ground
  queries, and the most-entered address in test 299's [dispatch] line (about 220 a frame: the battle overlay
  calls it from 274 places, each crossing into the main program). A call whose reads would fall in the 32 bytes
  under the caller's sp (where the game's code keeps its frames while it searches) is left to the generated
  code.
- **Both ship with their check on**: every call runs both ways and the generated code's result is kept; the
  log's [check] line gives, for each, the calls compared and different; the first two differences are
  captured as ux0:data/D012/state_089A12FC_N.bin / state_088BF4CC_N.bin.
- **Checked on the PC**: vita/natives/tests/gu_test.sh (every state number, values 0, 1 and others, changed
  jump tables; 400,000 cases at -O1 and -O3, 0 differ; 4 planted faults caught; with the check built in, 0 found
  different, and a planted fault found by it) and lookup_test.sh (sorted and unsorted tables, empty, negative
  and odd sizes, keys present, absent and past the ends, halfword keys with high bits; 200,000 cases, 0 differ,
  with the check 0 different; planted faults caught where they can show).

- **Test 299's result** (log 9fe85e75), the world map at the usual spot, "Hand-written: ground queries" on,
  off, on: the game core 14.64 / 14.94 / 14.77 M cycles a frame; 0x08A64400 10.0% / 11.0% / 10.1% of the frame
  (247k / 275k / 247k cycles a call, 6 calls a frame); 28.5 / 27.9 / 28.3 fps. The rule holds (both "on"
  windows below "off" on both counts): the rewrite stays on. About 0.17 M cycles a frame (1.2%) off the
  game core on the map.
- **The settings menu** keeps what a player uses (anti-aliasing, clocks, Cross confirms, identical costumes,
  the world map camera) and one developer switch: "Hand-written functions" (every rewrite at once, for
  on / off / on). Taken out, each with the code behind it:
  - "Depth ties" and "Overlays only": test 278's result (the user: the labyrinth's ground at the foot of the
    scenery right, Replay 20's ground as before) was never written here; both stay on, without switches.
  - "Hand-written: ground queries" and "Hand-written: swing bones": both measured and kept; their natives now
    follow "Hand-written functions" alone.
  - "Bypass: model matrices": always on (decided in test 285), so its switch, its [bypass] line and counters
    are out.
  - Two switches with no menu entry, off since tests 280 and 282: the model drawer's hand-written
    0x089B2974 / 0x089B2CCC (no faster, test 280) and "Second core: animation" (the frame slower, test 281):
    the natives, their hooks, d012_split.hpp, the [split] line and their cases in model_test.cpp are gone.
    "Hand-written: animation" (on since 279, no menu entry) is now just part of "Hand-written functions".
  - Test 191's call counters (the [calls] line: 0x089B1994 and 0x089B2DE8 calls a frame) and an empty stub
    for 0x0889DDBC.
- A setting changed in the menu was already in the log ("[settings] KEY on/off"); test 299's second line
  for it is out again.
- Checked: every generated unit that includes the natives compiles; the natives' tests pass (model,
  matrix bypass, collision, ground).

## Test 299 (ground queries: the check out, measured on / off / on)

Made on test 298.

- **Test 298's result** (log 1722673d): [ground-check] compared 52,847 probes (0x08896CBC) and 85,585 ground
  heights (0x088976E4) over the world map and Replay 17: 0 different (38 and 280 not compared: the generated
  code cut off by the call depth limit). The rewrite stays; its check is taken out (the natives, the
  [ground-check] line and its counters).
- **"Hand-written: ground queries"** (new setting, on at every start): the two natives alone, for this test's
  on / off / on. A setting changed in the menu is now written to the log ("[settings] NAME: On/Off"), so the
  windows can be found.
- The decision rule, fixed before the test: the rewrite stays switched on if, at the usual spot on the world
  map, the game core's median cycles a frame ([pmu] core 0) in each of the two "on" windows are below the
  "off" window's, and 0x08A64400's share ([pmu-fn]) is lower on than off. Otherwise it stays in the build
  switched off, and the next test looks at why.

## Test 298 (0x08A64400's two ground queries written by hand, shipped with their check on)

Made on test 297.

- **Test 297's result** (log D012_5): map frame 14.34 M game-core cycles (296: 14.66 M; before swing bones'
  rewrite, tests 279-284: 15.6-16.5 M), 29.0 fps on the map. Collision queries with a callback: only the
  sphere test, about 5 of its 11 calls a frame; the ray and moving-sphere tests never. The six captures of
  0x08A64400 all came from the world map: writing a file stops the game for about 8 s, which restarted the
  scene count (the capture's own bug). Enough for this rewrite: the map is where 0x08A64400 costs most.
- **Where 0x08A64400's time goes** (the six states replayed on the PC under callgrind, with the other
  hand-written functions on): about a third in two queries of the stage collision module, called from the
  battle overlay's 0x08A95CC4: 0x08896CBC (a probe mesh's face under a point; 5 functions, 346
  instructions) and 0x088976E4 (the ground height under a point; 17 functions, 1,005 instructions); the
  hand-written ray test 0x0889BEB0 most of the rest of the collision share.
- **Both written by hand, whole** (vita/natives/d012_native_ground.hpp, hooked at their starts): everything
  they call in them, no runtime call, nothing written to guest stack frames; v0 as each callee leaves it, f0,
  the hit record, C430 and S733 as the generated code leaves them. Behind "Hand-written functions".
- **The check is on** (d012_native_ground.hpp, kCheck): every call runs both ways, the generated code's result
  kept; the log's [ground-check] line gives the calls compared and different, and the first two differences
  of each are captured as ux0:data/D012/state_08896CBC_N.bin / state_088976E4_N.bin.
- **Checked on the PC** (vita/natives/tests/ground_test.sh, new): random probe meshes in every mode and random
  stages (see REWRITE_COLLISION.md); x86 -O3 two seeds, 20,000 of each query: 0 differ; with the check built
  in: 0 found different; planted faults caught. The six states of 0x08A64400 replay identically with the
  rewrite (RAM and registers at its return); 0x08A64400 runs about a fifth fewer host instructions.
- difftest: an overlay's call into the main program (it crosses modules through the host) now runs the callee
  for real in chain mode, and the dispatching after a call that hands back somewhere else goes on to the
  return, as the port's dispatch loop does; before, those calls were answered with made-up values. The
  byte copy and fill the generated code calls (psprecomp_native_copy_bytes / _fill_bytes) do their work in
  the harness's libraries instead of nothing. `--events` lists the calls the harness answered.
- Taken out: the [collision] line and its counters (answered), 0x08A64400 from vita/capture_functions.txt
  (captured).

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

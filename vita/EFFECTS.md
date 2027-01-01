# Where the game draws its effects

Read from the USA program (EBOOT.ELF, OVL_BATTLE_APP.ELF), the task names it registers, and 23 captured states (fights, the
world map). Tools: /home/claude/work/fx (tasks.py, eltypes.py, classify.py, live.py, dump.cpp); not in the tree.

## The effect engine (EFFECT_MANAGER, 0x088A5A98 registers its tasks)

- Drawing tasks: DrawFirst 0x088A60B8, DrawSecond 0x088A6120, DrawBefore 0x088A6180, DrawAfter 0x0885C3BC, CaptureBefore 0x088A6248,
  CaptureAfter 0x088A6278. Setup 0x08940CCC, then 0x08970794 walks the layer lists (heads at 0x09B6F498).
- 0x08949E2C (and 0x0894A960) draws one layer: for each element, its type (u16) picks an object from 0x089D95D0; vtable +36 is its
  draw. Types 1-161: 45 different draw functions, 50 types share an empty one (0x0894E390).
- Live in the captured states: 10, 11, 20 and 21 nearly always; a few of 80, 101, 105 and 110.

| Types | Draw | What | Leaf |
|---|---|---|---|
| 10 / 21 | 0x08955A84 / 0x08958DB4 | a sprite / a group of sprites | 0x08942FB8 > 0x089425DC |
| 11 / 20 | 0x08955E94 / 0x08956200 | a small model / a group of them | 0x08972194 |
| 53-57, 80 | 0x08961980 ... 0x089667E8 | more sprites | 0x08942FB8 |

- So two leaves draw nearly all of it. 0x089425DC: per sprite a matrix, a colour, blend, texture and one draw (vertex type 0x81, a strip of
  4 in every captured frame). 0x08972194: per model part the same (vertex types 0x98, 0x99).
- Blends: 2 x As with one, or with 1 - 2 x As. Depth tested, not written.
- Captured fights: 20-111 effect draws a frame, 50-80% of them with the texture and blend of the draw before. Exact repeats and
  draws too faint to show: next to none, so there are no free pixels to leave out.
- The whole disc, 377 different effect files, about 24,400 elements: type 20 32%, 11 28%, 21 17%, 10 11%; the two leaves 89%.
  The character with the most outside them: 24%.
- The EX Burst's sky is not an effect: org97, org98 and org99 in general_archive/field/field.bin, three domes each.
- Not captured: an EX Burst. From the GPU probes of its heaviest frames (510-523 draws, 17-18 Mpx in one scene): its largest draws are
  meshes of 72, 254 and 382 vertices with 128x64 textures, so most likely types 11 and 20, plus four full-screen 2D flashes.

## Outside the engine

Not to be rewritten (the user): the effects below are cheap or done. EX Revenge has its own pass (exr_filter), and so has the same effect's sepia in the story's scenes (test 381). The swirl entering
a gateway and starting a fight there is the game's own mesh reading the picture shown; tests 195-196 made that read
free of copies. The rewrite is the engine's two leaves and the EX sky's passes only.

| Task | Draws at |
|---|---|
| PROG_EFFECT_MANAGER::Draw | 0x0885A41C |
| MAP_UNIQUE_MANAGER FirstDraw / SecondDraw / Draw | 0x08B5354C / 0x08B535C4 / 0x08B5363C |
| MAP_DISTORTION_MANAGER::Draw | 0x0889586C |
| SCRAPE_MANAGER Draw / DrawAlpha | 0x0884BF0C / 0x0884BFE0 |
| CRYSTAL_MANAGER Draw / DrawEffect | 0x08ABBB78 / 0x08ABBBE0 |
| GLASS_CRACK::Draw | 0x08ACE908 |
| SUPER_SKILL::DrawFlash | 0x08A3E268 |
| BRAVE_BREAK_EFFECT::Draw | 0x08AEAF28 |
| SCREEN_FADE Draw... | 0x08873A64 |
| Sepia / DEPTH_BLUR::Draw | 0x08875B40 / 0x08861208 |

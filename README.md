# D012Native

A native PS Vita port of *Dissidia 012 Duodecim Final Fantasy* (PSP, USA ULUS10566 v1.00) written by Claude.

The game's MIPS code is statically recompiled to C++, and then into a native ARM application. Claude wrote a new GE-to-GXM renderer layer.

This project is based on [Dissidia012-pc](https://github.com/VCKing101/Dissidia012-pc) by VCKing101 (in `port-src/`) and [PortableKit](https://github.com/TeamGDB/PortableKit) by TeamGDB (in `PortableKit/`) under the MIT License.

> **Please provide your own legally obtained copy of the game.**

## Progress

### Features

- PS Vita native 960x544 resolution @ 444 MHz

- 30 fps in at least 90% of the time

- PSP save, cheat, and mod support
	+ cheats are bundled
	+ unlock Aerith assist cheat; keep on to have her at all times

- In-game port settings menu (hold SELECT)
	+ save state (new), cheats, game settings, display settings

- Vertical camera (from Dissidia012-pc)

- 4x MSAA
	+ dynamically drops to 2x MSAA or off in heavy battle scenes (new)

- Change opponent costume in free battles

- Part of the game code rewritten for optimization on vita

- Partially rewritten renderer pipeline (new)

- PSP maths used in replays recorded on PSP/PSP bubbles/Adrenaline (new)

- More detailed character shadows (new)
	+ original shadows were dark circles and ovals; new ones are less detailed top-down projection copies of the character; basically you now control two characters at once lol

### Bug fixes of original game

- Character models going above the polygon limit no longer crashes the game (reallocated overflowed memory)

- Scrolling lag in equipment menus that plagued Adrenaline is gone (font cache)

- Cheats now work in Edge of Madness and Order's Sanctuary (original PSP cheat codes were wrong)

- Identical costumes in free fights

### PSP maths

PSP has its own vector unit for math calculations, which does not follow standard math rules. Thus, the same replay battle will play differently on a PSP from a PC or a PS Vita port. This is also why some replays play differently on emulators like PPSSPP (personal experience).

This recompilation adds the ability to detect replays recorded on a PSP hardware, including those from the PSP bubble and Adrenaline version. Upon detection, the port will use original PSP maths for playback. Replays recorded in this port, or the original PC port, will not be affected.

In other words, PSP-recorded replays now play correctly in this port. Replays recorded in this port *cannot* be played correctly on PSP hardware.

### Performance

**The following section is analyzed and mostly written by Claude**

Frames displayed per second, sampled once per second, from the log of test build 296. The performance counter
plugin was installed during the run and costs about 2 ms per frame, so the game runs slightly faster without it.

| Scene | Minimum | 5th percentile | Median | Maximum |
|---|---|---|---|---|
| World map (Mirage Tower, build 228) | 21.3 | 22.9 | 24.0 | 26.7 |
| World map (Mirage Tower, build 296) | 25.2 | 26.6 | 28.1 | 30.8 |
| World map (Mirage Tower, build 390) | 29.0 | 29.9 | 30.0 | 30.2 |
| Battle replay (Replay 17, heavy effects, build 228) | 18.8 | 22.4 | 27.4 | 31.0 |
| Battle replay (Replay 17, heavy effects, build 296) | 17.4 | 23.0 | 29.2 | 31.7 |
| Battle replay (Replay 17, heavy effects, build 390) | 26.1 | 29.4 | 30.0 | 31.3 |

The game core's work per frame on the world map fell from 15.6-16.5 M cycles (builds 279-284) to 14.7 M (build 296), and the world map's median rose from 24.0 fps (build 228) to 28.1 fps. Mirage Tower has four enemies on the map, and is the heaviest area. Earlier builds saw FPS drops in other areas when moving through the forest, but when Mirage Tower moved up to 20+, those areas reached a stable 30 FPS. Onrac also has four enemies in the area, though these enemies are scattered, unlike Mirage Tower, where they can be concentrated in the same frame.

Dissidia's battle replays are real-time replays of exact battle commands of a recorded battle. This gives a reproducible performance benchmark. Replay 17 is a heavy battle between a modded Terra and Lightning, each with their own assists, on the stage of Orphan's Cradle Ω. In my test, this is the heaviest stage I could find. This replay also has GPU-limited frames during heavy effects.

## Building

### Hardware requirements

- **Operating system:** Linux, or Windows 10/11 with WSL 2 and Ubuntu
- **Disk space:** around 25 GB for the VitaSDK, the FFmpeg sources and the build directory.
- **Memory:** at least 8 GB

### File preparation

1. **Disc image.** Create an ISO of your own copy of Dissidia 012 (USA, ULUS10566)
2. **Decrypted executable (`EBOOT.ELF`).** In PPSSPP, enable Settings > Tools > Developer tools > "Dump decrypted EBOOT.BIN on game boot" and start the game. Rename the `PSP/SYSTEM/DUMP/ULUS10566.BIN` file to `EBOOT.ELF`
3. **Overlays.** Extract `OVL_BATTLE_APP.ELF`, `OVL_MENU_APP.ELF`, `OVL_EXTRA_APP.ELF` and `LIBSUPPREACC.PRX` from `PSP_GAME/USRDIR/data/module` in your ISO
4. **Console keys (`keys.txt`).** For encrypting and decrypting PSP saves. Search on archive.org for PSP keys

### On PC
Place all the required files and the `build.bat` file in the same folder. Download the repo as a ZIP file and place in the same folder. Double-click `build.bat`. When it finishes, `D012Native.vpk` is in the same folder.

### On Linux
Create a `game/` directory in the repository root and copy `EBOOT.ELF` and the four overlay files into it. Alternatively, set `D012_GAME_DIR` to the directory that contains them. Then run in the terminal:

```sh
bash setup-wsl.sh     # first build: installs the build tools, the VitaSDK and FFmpeg
./build.sh            # later builds
```

The VPK is written to `build/D012Native.vpk`.

### LiveArea images and cheats

The LiveArea images packed into the VPK are in `vita/livearea/`: `icon0.png` (128x128), `bg.png` (840x500), `startup.png` (280x158) and `pic0.png` (960x544), all 8-bit indexed PNGs. Replace them to use your own. If the folder is removed, the plain images in `port-src/port/vita/sce_sys` are used instead.

The cheats go into `ux0:data/D012/cheats`.

## Installation

Install `build/D012Native.vpk` with VitaShell, then copy the following files to the Vita:

| File | Location |
|---|---|
| Decrypted executable (`EBOOT.ELF`) | `ux0:data/D012/EBOOT.ELF` |
| Console keys | `ux0:data/D012/keys.txt` |

Game ISO image, saves, DLCs, and mods all follow the PSP/Adrenaline scheme: `ux0:pspemu/PSP/SAVEDATA` and `ux0:pspemu/PSP/GAME/ULUS10566`. You're good to go if you already play Dissidia Duodecim in Adrenaline.

### Vita plugin requirement

| Plugin |  | Installation |
|---|---|---|
| `libshacccg.suprx` | Required | Extract with ShaRKF00D or the PIB Configuration Tool and place in `ur0:data/`|
| `CapUnlocker.skprx` | Required | Place in `ur0:tai/` and add `ur0:tai/CapUnlocker.skprx` under `*KERNEL` in `ur0:tai/config.txt`|
|PSVshellPlus| Optional| [Follow instructions](https://github.com/GrapheneCt/PSVshellPlus)|

### Performance counter plugin

The plugin is only needed for performance measurements. Copy `build/d012_pmu.skprx` to `ur0:tai/`, add the line `ur0:tai/d012_pmu.skprx` under `*KERNEL` in `ur0:tai/config.txt`, and restart the Vita. When the plugin is loaded, the log begins with `[pmu] d012_pmu.skprx found` and reports CPU counter values every 5 seconds. To uninstall it, remove the line and restart. The plugin makes the game run 2 ms slower.

## License

The original work in this repository is released under the MIT License (`LICENSE`). `port-src/LICENSE` and
`PortableKit/LICENSE` cover the projects it is based on, and third-party components and their licenses are listed in
`PortableKit/docs/SOURCE_PROVENANCE.md`. The game and its code, data, artwork, music and text are the property of
Square Enix and are not covered by these licenses; see `port-src/NOTICE.md`.

This project is not affiliated with or endorsed by Square Enix or Sony. *Dissidia*, *Final Fantasy* and PlayStation
are trademarks of their respective owners.

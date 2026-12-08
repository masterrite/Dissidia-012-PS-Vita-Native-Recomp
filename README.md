# D012Native

A native PS Vita port of *Dissidia 012 Duodecim Final Fantasy* (PSP, USA ULUS10566 v1.00). This is still under development. Logging and testing switches are left in. Please build on your own PC.

The game's MIPS code is statically recompiled to C++ and compiled with the VitaSDK into a native ARM application that
runs at the Vita's native resolution of 960x544. The PSP system layer (kernel, system modules, GE renderer on GXM,
audio, input and save data) is provided by [PortableKit](https://github.com/TeamGDB/PortableKit).

This project is based on [Dissidia012-pc](https://github.com/VCKing101/Dissidia012-pc) by VCKing101 (in `port-src/`)
and on PortableKit (in `PortableKit/`), both released under the MIT License.

> **You need your own legally obtained copy of the game.** This repository contains no game code, game data or keys,
> and none are distributed. You supply your own decrypted `EBOOT.ELF`, from which the game code is generated on your
> machine, and your own `keys.txt`. The VPK you build contains the game's code: do not distribute it.

## Features

- Currently a dev build.
- The game is playable through the menus, story mode and battles.
- Runs at the stock 444 MHz CPU clock and 960x544.
- 4X MSAA anywhere except battles.
- Vita-specific work includes a GXM renderer, hand-written replacements for hot game functions (bit-exact, each
  verified against the generated code), audio on a separate core, a font glyph cache, a fix for the crash when a
  character and its assists exceed the polygon budget, and an optional kernel plugin for performance counters
  (`port-src/port/vita/pmu_plugin`).
- A right-stick battle camera.
- Cheat support by holding down Select button.
- In development: selecting the CPU opponent's costume with Square, rewrite of game code and renderer code.

## Dev features

- **Tap left half of the screen**: Logging screen.
- **Hold down SELECT button**: Game settings, which includes cheat support and game code/renderer profiling for development.
- **Tap back panels**: Memory snapshot.

### Performance

Frames displayed per second, sampled once per second, from the logs of test builds 227 and 228. The performance
counter plugin was installed during these runs and cost about 2 ms per frame, so the game runs slightly faster
without it.

| Scene | Minimum | 5th percentile | Median | Maximum | Duration |
|---|---|---|---|---|---|
| Battles (five Quick Battles, build 227) | 6.2 | 26.4 | 30.0 | 32.0 | 242 s |
| Battle replay (Replay 17, build 228) | 18.8 | 22.4 | 27.4 | 31.0 | 138 s |
| World map with four enemies (build 228) | 21.3 | 22.9 | 24.0 | 26.7 | 543 s |

Dissidia's battle replays are real-time replays of exact battle commands of a recorded battle. This gives a reproducible performance benchmark. Replay 17 is a heavy battle between a modded Terra and Lightning, each with their own assists, on the stage of Orphan's Cradle Ω. In my test, it is the heaviest stage I could find. The four lowest battle samples (6.2, 8.2, 8.6 and 12.7 fps) are one-second stalls in three of the five battles;
all other battle samples were above 22 fps. Loading screens are excluded.

## Requirements

- **Operating system:** Linux, or Windows 10/11 with WSL 2 and Ubuntu (run `wsl --install -d Ubuntu` in an
  administrator PowerShell, then restart).
- **Disk space:** about 25 GB for the VitaSDK, the FFmpeg sources and the build directory.
- **Memory:** at least 8 GB. Each generated source file needs more than 1 GB to compile, so the build limits how many
  compile at once.
- **Build time:** the first build compiles all of the generated game code and takes several hours. Later builds only
  recompile what changed, and ccache is used when installed.
- **Game:** your own copy of Dissidia 012 (USA, ULUS10566).
- **PS Vita:** with HENkaku/Ensō and VitaShell to install the VPK, the plugins listed under
  [Vita plugins](#vita-plugins), and Adrenaline's folder layout, which the port shares.

## Preparing the game files

1. **Disc image.** Create an ISO of your own USA version UMD, for example with a PSP running custom firmware.
2. **Decrypted executable (`EBOOT.ELF`).** In PPSSPP, enable Settings > Tools > Developer tools > "Dump decrypted
   EBOOT.BIN on game boot" and start the game from your ISO once. PPSSPP writes `PSP/SYSTEM/DUMP/ULUS10566.BIN` to
   its memory stick folder. Rename that file to `EBOOT.ELF`. The output of pspdecrypt is the same file.
3. **Overlays.** Extract `OVL_BATTLE_APP.ELF`, `OVL_MENU_APP.ELF`, `OVL_EXTRA_APP.ELF` and `LIBSUPPREACC.PRX` from
   `PSP_GAME/USRDIR/data/module` in your ISO (7-Zip can open ISO files).
4. **Console keys (`keys.txt`).** For encrypting and decrypting PSP saves. Search on archive.org for psp keys.

### On PC
Place all the required files and the `build.bat` file in the same folder.

### On Linux
Create a `game/` directory in the repository root and copy `EBOOT.ELF` and the four overlay files into it.
Alternatively, set `D012_GAME_DIR` to the directory that contains them.

## Building

### Windows

Double-click `build.bat`. When it finishes, `D012Native.vpk` is in the same folder.

### Linux

```sh
bash setup-wsl.sh     # first build: installs the build tools, the VitaSDK and FFmpeg
./build.sh            # later builds
```

The VPK is written to `build/D012Native.vpk`.

The first build takes several hours. The generated game code in `vita/work/` and the VPK contain the game's code and
must not be distributed.

### LiveArea images and cheats

The LiveArea images packed into the VPK are in `vita/livearea/`: `icon0.png` (128x128), `bg.png` (840x500),
`startup.png` (280x158) and `pic0.png` (960x544), all 8-bit indexed PNGs. Replace them to use your own. If the folder is
removed, the plain images in `port-src/port/vita/sce_sys` are used instead.

The cheats go into `ux0:data/D012/cheats`.

## Installation

Install `build/D012Native.vpk` with VitaShell, then copy the following files to the Vita:

| File | Location |
|---|---|
| Decrypted executable | `ux0:data/D012/EBOOT.ELF` |
| Disc image | Any ULUS10566 `.iso` in `ux0:pspemu/ISO/`, or `ux0:data/D012/disc.iso` |
| Console keys | `ux0:data/D012/keys.txt` |
| Saves, DLC and mods | Adrenaline's layout: `ux0:pspemu/PSP/SAVEDATA` and `ux0:pspemu/PSP/GAME/ULUS10566` |
| Settings | `ux0:data/D012/env.txt` |
| Log | `ux0:data/D012/log.txt` |

The application reads the game only from an ISO (not the PS Store version) and does not decrypt any executable; it
uses the `EBOOT.ELF` you supplied. The `[keys]` line in the log reports how many keys were loaded. Without `keys.txt`,
encrypted PSP saves cannot be read or written.

### Vita plugins

| Plugin | Status | Installation |
|---|---|---|
| `libshacccg.suprx` | Required | Extract it with ShaRKF00D or the PIB Configuration Tool; it must be in `ur0:data/`. The VPK includes precompiled shaders, and any shader not among them is compiled on the Vita. |
| `CapUnlocker.skprx` | Required | Copy it to `ur0:tai/`, add `ur0:tai/CapUnlocker.skprx` under `*KERNEL` in `ur0:tai/config.txt` and restart. Allows the game to use the reserved core. |
| `d012_pmu.skprx` (performance counters) | Optional | See below. |

### Performance counter plugin (optional)

The plugin is only needed for performance measurements. Copy `build/d012_pmu.skprx` to `ur0:tai/`, add the line
`ur0:tai/d012_pmu.skprx` under `*KERNEL` in `ur0:tai/config.txt`, and restart the Vita. When the plugin is loaded,
the log begins with `[pmu] d012_pmu.skprx found` and reports CPU counter values every 5 seconds. To uninstall it,
remove the line and restart. The game runs normally without it.

## License

The original work in this repository is released under the MIT License (`LICENSE`). `port-src/LICENSE` and
`PortableKit/LICENSE` cover the projects it is based on, and third-party components and their licenses are listed in
`PortableKit/docs/SOURCE_PROVENANCE.md`. The game and its code, data, artwork, music and text are the property of
Square Enix and are not covered by these licenses; see `port-src/NOTICE.md`.

This project is not affiliated with or endorsed by Square Enix or Sony. *Dissidia*, *Final Fantasy* and PlayStation
are trademarks of their respective owners.

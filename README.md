# D012Native

A native PS Vita port of *Dissidia 012 Duodecim Final Fantasy* (PSP, USA ULUS10566 v1.00). This project is based on [Dissidia012-pc](https://github.com/VCKing101/Dissidia012-pc) by VCKing101 (in `port-src/`)
and on [PortableKit](https://github.com/TeamGDB/PortableKit) (in `PortableKit/`) by TeamGDB. The original MIPS code is statically recompiled into C++. Claude wrote a new GE-to-GXM renderer.

The goal is to run at full speed at native resolution, and keeping everything as vanilla as possible, plus a couple quality-of-life functions.

**Provide your own legally obtained US version of the game ISO.** See below for other requirements.

## Features

- Fully playable at native PS Vita 960x544 resolution and stock 444 MHz CPU clock
- Direction keys for camera are mapped to the right stick
- In-game port settings screen (hold down SELECT key)
- Support for PSP saves, mods, and cheats
- Vertical camera in story mode on map world (from Dissidia012-pc)
   - invert directions in the settings
- Costume selection for opponents in free battles
- 4x MSAA outside battles

## Bug fixes from original game

- Starting battles with polygon counts exceeding the polygon limit no longer crashes the game
- Menu scrolling no long lags 

## Performance

> This section is written by Claude, which analyzed the logs.

Frames displayed per second, sampled once per second, from the logs of test builds 227 and 228. The performance
counter plugin was installed during these runs and cost about 2 ms per frame, so the game runs slightly faster
without it.

| Scene | Minimum | 5th percentile | Median | Maximum | Duration |
|---|---|---|---|---|---|
| Battles (Light graphics, build 227) | 6.2 | 26.4 | 30.0 | 32.0 | 242 s |
| Battle replay (Heavy graphics, build 228) | 18.8 | 22.4 | 27.4 | 31.0 | 138 s |
| World map with four enemies (Mirage Tower, build 228) | 21.3 | 22.9 | 24.0 | 26.7 | 543 s |

The four lowest battle samples (6.2, 8.2, 8.6 and 12.7 fps) are one-second stalls in three of the five battles;
all other battle samples were above 22 fps. Loading screens are excluded.

## Installation

### Vita plugin requirements

| Plugin | Status | Installation |
|---|---|---|
| `libshacccg.suprx` | Required | Extract it with [ShaRKF00D](https://github.com/OsirizX/ShaRKF00D) or the [PIB Configuration Tool](https://github.com/SonicMastr/PIB-Configuration-Tool); it must be in `ur0:data/`. |
| [`CapUnlocker.skprx`](https://github.com/GrapheneCt/CapUnlocker) | Required | Copy it to `ur0:tai/`, add `ur0:tai/CapUnlocker.skprx` under `*KERNEL` in `ur0:tai/config.txt` and restart. |
| `d012_pmu.skprx` (performance counters) | Optional | See below. |

### File requirements

Install `D012Native.vpk` with VitaShell, then copy the following files to the Vita:

| File | Location |
|---|---|
| Decrypted executable (see below) | `ux0:data/D012/EBOOT.ELF` |
| Disc image | ULUS10566`.iso` in `ux0:pspemu/ISO/`, or `ux0:data/D012/disc.iso` |
| Console keys | `ux0:data/D012/keys.txt` |

The application reads the game only from an ISO (not the PS Store version) and does not decrypt any executable. It reads saves and mods directly from your `pspemu` folder.

### Performance counter plugin

This plugin is only needed for performance measurements. Copy `build/d012_pmu.skprx` to `ur0:tai/`, add the line
`ur0:tai/d012_pmu.skprx` under `*KERNEL` in `ur0:tai/config.txt`, and restart the Vita. When the plugin is loaded,
the log begins with `[pmu] d012_pmu.skprx found` and reports CPU counter values every 5 seconds. The game runs normally without it.

### Cheats

The cheat.txt file goes into `ux0:data/D012/cheats`. Cheats are in CWCheat format.

## Building
> This section is also written by Claude

### Requirements

- **Operating system:** Linux, or Windows 10/11 with WSL 2 and Ubuntu (run `wsl --install -d Ubuntu` in an
  administrator PowerShell, then restart).
- **Disk space:** about 25 GB.
- **Memory:** at least 8 GB.
- **Build time:** the first build compiles all of the generated game code and takes several hours. Later builds only
  recompile what changed, and ccache is used when installed.
- **Game:** your own copy of Dissidia 012 (USA, ULUS10566).

## Preparing the game files

1. **Disc image.** Create an ISO of your own UMD, for example with a PSP running custom firmware.
2. **Decrypted executable (`EBOOT.ELF`).** Use pspdecrypt or PPSSPP. In PPSSPP, enable Settings > Tools > Developer tools > "Dump decrypted
   EBOOT.BIN on game boot" and start the game from your ISO once. PPSSPP writes `PSP/SYSTEM/DUMP/ULUS10566.BIN` to
   its memory stick folder. Rename that file to `EBOOT.ELF`.
3. **Overlays.** Extract `OVL_BATTLE_APP.ELF`, `OVL_MENU_APP.ELF`, `OVL_EXTRA_APP.ELF` and `LIBSUPPREACC.PRX` from
   `PSP_GAME/USRDIR/data/module` in your own ISO.
4. **Console keys (`keys.txt`).** These are published in several open-source PSP projects, such as PPSSPP. Search on archive.org for "psp keys".

Create a `game/` directory in the repository root and copy `EBOOT.ELF` and the four overlay files into it.

### Windows

Double-click `build.bat`. When it finishes, `D012Native.vpk` and `d012_pmu.skprx` are in the same folder.

### Linux

```sh
bash setup-wsl.sh     # first build: installs the build tools, the VitaSDK and FFmpeg
./build.sh            # later builds
```

The VPK is written to `build/D012Native.vpk`.

## License

The original work in this repository is released under the MIT License (`LICENSE`). `port-src/LICENSE` and
`PortableKit/LICENSE` cover the projects it is based on, and third-party components and their licenses are listed in
`PortableKit/docs/SOURCE_PROVENANCE.md`. The game and its code, data, artwork, music and text are the property of
Square Enix and are not covered by these licenses; see `port-src/NOTICE.md`.

This project is a hobby project and is not affiliated with or endorsed by Square Enix or Sony. *Dissidia*, *Final Fantasy* and PlayStation
are trademarks of their respective owners.

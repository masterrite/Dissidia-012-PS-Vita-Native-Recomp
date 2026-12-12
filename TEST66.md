> **Test 76 removed these experiments.** The native vector angle, native map
> records, borrowed geometry and the map path profile were measured on the
> Vita with each on and off, and none changed the frame time (test 66; test
> 75: map records on 65.9 ms/frame, off 65.5-66.9). Their code, switches, hooks
> and checks are gone; this file stays as their record.

# Dissidia 012 Vita test 66: experimental switches

(Written for test 66; this file used to be headed "test 67". Since test 74
the switches' code is placed by `vita/perf/hooks.txt`, a switch whose hook a
build lacks shows "(not in this build)" in the menu and cannot be turned on,
and `build.sh` refuses a corpus without the hooks. Test 73 shipped without
the map hooks: in it, Native map records and Profile map paths did nothing.)

Build with the usual test 65 toolchain and `bash build.sh`. The target is
`build/D012Native.vpk`. The archive includes the updated pre-generated units.
Use the same game data, save, clocks, and native 960×544 settings for each run.

## Switches

Hold SELECT, open **Engine settings**, and toggle **Native angle**, **Borrow geometry**,
**Native map records**, or **Profile map paths** between replays. The menu also
contains **Mark map**, **Mark gateway**, and **Mark battle**. Marking logs the four
current settings. Menu changes last for this session. On launch the four switches
use their env.txt values, defaulting to off.
The test 65 batching fix remains enabled by default.

| Line | Effect |
|---|---|
| `NATIVE_ANGLE=1` | Native control flow for 0x08867FEC and a specialized normalizer for default VFPU prefixes. Retains the guarded calls and the original inverse-cosine arithmetic. Look for `[angle]` hits. |
| `BORROW_GEOMETRY=1` | Lends the drawer the slot's vertex and index vectors through synchronous submission. Slot recycling, producer synchronization and the final GPU upload still run. Look for `geometry handoff: borrowed`. |
| `NATIVE_MAP_LOW=1` | Fuses the low record-type branch inside 0x089B1994 for types below 76 except 72. Other types use the generated handlers. Look for `[map-low]` hits. Its frequency on your route remains to be measured. |
| `PATH_PROFILE=1` | Logs entry flag counts and the record types reaching the dispatch at 0x089B1B30. These counts cover visits to that point, not every record the routine sees. Use a separate diagnostic run. |


## Run the comparison

1. Turn the four benchmark switches off in Engine settings. Cold boot and go from menu to battle and back twice. Listen for audio gaps and keep the log. Overlay lines already distinguish the initial full parking scan from later sparse parks, and report park/restore times.
2. In each scene, hold SELECT, choose **Mark map**, **Mark gateway**, or **Mark battle**, then immediately close Settings. Play the same 35-second route or fight from the same save. The analyzer skips the first five seconds. Move between scenes after the full window. All replays can share one log. Each marker records its active switch settings.
3. For battle, disable the SELECT kill cheat and play the same replay each time. Repeat with the angle, geometry and low-record switches **one at a time**. Look for the switch state on the [bench-config] line. Compare character poses, effects and HUD, especially during scene switches. Repeat any promising result, then test the beneficial changes together.
4. Run once with `PATH_PROFILE=1` for the record mix. Leave it off during speed comparisons.

From the source root, run:

```sh
python3 vita/perf/compare_test66.py log.txt
```

For older logs, pass an explicit interval such as `--window battle:283:433`.
Each result summarizes the logged interval reports, including the worst observed
frame. The one-second frame averages cannot recover individual-frame percentiles.
The guest residual has already had renderer waits subtracted. Drawing time and
pipe-stage percentages are sampled elapsed time. The separate `[pipe]` line
splits queue work, slot cleanup, display queue submission and GPU finish at flip.
The renderer continues to report geometry copies into GPU buffers. Flip-to-screen
is presentation latency, including time after queue submission.

## Host checks

```sh
python3 vita/tests/hot_natives/run_test66.py
```

The angle cases compare hashes of guest register bits and scratch stack memory
for the two entry modes. The map cases compare the specialized branch with the
generated blocks. The ownership check exercises full and lite draws and
exception unwinding. These tests do not exercise Vita GXM, device scheduling,
or audible output. The general PortableKit runtime suite passes in full: its two
failures on test 65 were stale expectations in `tests/test_main.cpp`, not runtime
faults. `test_parked_functions` counted name-table entries that the direct-table
restore does not bring back by design (dispatch and `has_function()` read the
slots, which do come back; only `function_count()` and names in diagnostics miss
them), and the interpreter test expected the miss message without the registers
the runtime now appends to it.

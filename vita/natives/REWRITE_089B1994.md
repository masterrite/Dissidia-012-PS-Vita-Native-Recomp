# 0x089B1994: the real rewrite of the channel evaluation (the plan, and where it stands)

## Why

Tests 222-229 hand-wrote only the cheap parts of 0x089B1994 (the channel loop, the single-key
channel, the slerp on the context's VFPU registers in place). Each channel's keyframe evaluation
still runs the generated code's own statements (`d012_native_089B1994_evaluate.inc`, made by
`make_evaluate.py`): the VFPU register file in the context, masked guest memory accesses, helper
calls. Measured, that gained almost nothing (test 224: -3.6% a call on the map; test 228: the fast
paths +5,098 cycles a call). The two animation functions take about 8% of a map frame (~3 ms).

The goal: the evaluation written from what it computes, as ordinary C++. Values live in locals
(NEON/VFP registers), guest memory is read through plain pointers, no helper glue. Bit-exact with the
generated code: the same float operations in the same order, and the VFPU's own approximations
(vasin, vsin, vrcp, vsqrt, vh2f) through the runtime's own functions, so results are identical.
At the end of a channel, only what the statements leave behind is written back: the bone, the
cursor, the s registers the loop reads, and the VFPU registers and control the statements leave
(stored once, not kept in the context during the computation).

## How it is checked

- Exactness: a PC harness against the extracted statements (as `tests/statements_native_test.cpp`):
  random channels of every type, kind, key format and count, weights 1 / 1.5 / 0.5 / inf / NaN / 0 / -1,
  random VFPU state; memory, cursor, s registers, VFPU registers and control compared bit for bit,
  NaNs included. x86 and ARM (qemu-arm -cpu cortex-a9). Planted faults must be caught. Then the
  difftest (`--abi`, chain and no-chain) of the whole function, and Replay 17 staying identical.
- The gain: the switch pmu.cpp flips every 5-second report, paired neighbouring windows,
  0x089B1994's cycles a call. Rule fixed before the run: a gain only if the paired mean is lower
  with t below -2 on both the map and Replay 17.

## The evaluation's paths (from L_089B1BD0; the record is at s1 - 16)

Inputs: record +8 u16 format (bit 7: half-float keys; bits 0-3: interpolation type), +10 u16 key
count, +12 u8 components, +13 u8 target kind, +4 u32 keys; the cursor (u16 at s5, a byte offset);
the time f23; the weight f22; blend mode (sp+16); 1.0 in f25.

Key stride: components * 4 + 4 bytes (float keys), half that for half keys. Types 2 and 3 use a
different stride (type 2: components * 2 + ..., type 3: components * 4 + ...; see L_2358 / L_208C).

1. **Count < 2**: the first key, fraction 0 (L_2374 half, L_2364 float).
2. **Key search** (count >= 2): from the cursor's key (one further if below the last), forwards while
   the next key's time <= t, backwards while this key's time > t; cursor stored back. Half keys'
   times through 0x089B1960 (exponent + 112 unless +-0). t equal to the key's time: fraction 0 at
   that key (L_22DC / L_22E4). No next key: fraction 0. Else (t - t0) / (t1 - t0).
3. **Interpolation** (by the format's low 4 bits):
   - 0: the key's own values (half: lv.s pairs + vh2f; float: lv.s x4), no blend between keys.
   - 1: lerp of two keys (L_23D0 half, L_2394 float): q0 + (q1 - q0) * fraction.
   - 2: (L_256C half, L_24EC float) a curve of four values per key (Hermite-like, from 0x7D6AFC04 on).
   - 4: slerp of two quaternions (L_212C half, L_221C float): dot saturated to [-1, 1], shortest
     path (negate q1 if dot < 0), near-equal -> lerp, else the asin / sqrt / sin weights.
   - other: the key's values as type 0 (falls to L_1CD0).
4. **Target** (record +13): 72 -> bone+80 (flags |= 1, slot bit 1); 73-75 -> bone+96 (|= 2, bit 2);
   76 and up -> bone+112 (L_209C: bit 4 / 8 / 16 for 76 / 77 / other, bone[66] bits 5-6 cleared then
   32 or 64 set for 77 or above, bits 2-4 of the flags rewritten). Blend mode 0: the weight into
   bone[204 + (kind - 73) * 4] and the bit into bone[200] (also << 16 when the weight is above the
   constant at 0x089D21B0).
5. **Write**: 73 / 74 -> L_22EC (a rotation built from the values: a different write).
   Weight < 1: kind 75 -> L_2424 (slerp of the bone's current value toward the result by the weight);
   others -> L_205C (bone + (result - bone) * weight). Else the plain write (sv.q).
6. Then the loop's continuation (i + 1 at sp+8; L_1D6C).

## How often each path runs (the map, test 211's and 222's counts, a frame)

1,018 channels evaluated: 737 a single half key of type 0; 281 several keys, 274 of them slerp
(type 4, half keys). Kinds: 72: 263, 75: 385, 76 and up: 370 (73/74 never on the map). 979 plain
writes, 38 weighted. The multi-key channels cost about 2,000 guest instructions each (test 223):
they are where the time goes.

## Order of work

1. The half-key paths: search, types 0 / 1 / 4, kinds 72 / 75 / 76+, plain and weighted writes,
   kind 75's weighted slerp. Covers every channel counted on the map.
2. The float-key paths and types 2 / 3, kinds 73 / 74 (L_22EC).
3. Anything not yet written keeps the extracted statements, so the native is complete at every
   step; the harness says which paths are native.

## Status

- 2026-12-10: paths mapped (this file).
- Test 251: step 1 done (`evaluate_native`): half keys, types 0 / 1 / 4 / C000-keeping types, every kind but
  73 / 74, plain and weighted writes; kind 75 weighted, float keys, types 2 / 3 still the statements.
  0 differences in ~140,000 compared channels (x86 -O1 / -O3, ARM under qemu); PC: slerp channel 1,509 -> 657
  instructions, single key 497 -> 321. Waiting for the Vita's paired windows (the rule above).
- Next: what remains of the 657 (the VFPU's half conversion and its branches, the lane write-back), then step 2.

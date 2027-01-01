# The model module by hand (tests 279 on)

Working notes for the rewrite of 0x089B0000-0x089BFFFF. Each function is written from what it computes,
checked against its generated function by tests/model_test.cpp (model_test.sh <generated dir> <out> g++ -O2
<cases> <seed> <which>), and hooked by vita/apply_hot_natives.py (NATIVES, NATIVES_WITH_RUNTIME).

## Done (d012_native_model.hpp, "Hand-written: animation")

| Function | What | Test |
|---|---|---|
| 0x089B296C | 0x089B263C with flags 0xFFF | (through 263C) |
| 0x089B263C | an object's attachments and motions | which 1 |
| 0x089BD534 | an attachment's clip time and frame tables | which 2 |
| 0x089BD344 | a channel's value into the attachment (jump table 0x089D26A8) | which 3 |
| 0x089B9150 | 0x089B1994's other channels: 0x089B86C4, then 0x089B83AC / 0x089B81B4 | which 4 |
| 0x089B86C4 | 0x089B9150's channel into a block of groups (with 0x089B7F58, 0x089B7F8C, 0x089B7DF0 as helpers) | which 5; helpers which 6, 7 |
| 0x089B83AC | a value into a bone by kind (table at 0x089D21AC; lerp, slerp, Euler; 66, 67, 71) | which 8 |
| 0x089B81B4 | a value into a material color by kind (130-136, 152) | which 9 |
| 0x089B2974 | the skeleton's bone matrices (library VFPU operations on a local register copy) | which 10; timing 11 |
| 0x089B2CCC | whether a bone is another's ancestor | which 12 |

0x089B86C4 shares 0x089B1994's search and its lerp, Bezier and slerp (the same instructions); model::Vfpu is
the local file of lanes 0-31 those use. Type 3 (and any type other than 0, 1, 2, 4): per component the cubic
0x089B7F8C solved for the time and the Bernstein weights of its result on the key's value and the next key's
(model::bernstein), key times and those values by the integer half conversion (0x089B7F58), not vh2f.

## Not yet

What 0x089B83AC, 0x089B81B4 and 0x089BD344 call (python3 /tmp/subtree.py 089B83AC 089B81B4 089BCF88): 0x089BA46C,
0x089B0FE0, 0x089B10D4, 0x089B0C0C, 0x089B15F4, 0x089B16D0, 0x089BCF88 and everything under them, about 90
functions, some outside the model module (0x089AB4FC-0x089AE1E4, 0x08935524, 0x08935828). On the map's profile
(test 278) 0x089B1994's time is all its own (2.36 ms with callees, 2.36 alone): this subtree is cold there.
Batch 2 (test 347): 0x089B46F8 > 0x089B4480 > 0x089B2DE8 and 0x089BD8CC, with every callee, in
d012_native_draw.hpp.

#!/usr/bin/env python3
"""Entry states for 0x089B46F8 (the model drawer) on a captured battle state's RAM, for difftest
(draw_states.sh runs them).
usage: draw_states.py BASE_STATE OUT_STATE SEED      (or: draw_states.py BASE_STATE --list)
The models are the real ones in the captured RAM: every address that holds a model as 0x089B4480 reads one
(a part table, part lists at +84 with lhu(+88) entries naming parts that have meshes, group and material
tables). Each seed picks one, flags (the four state-mask bits and 0x100/0x200), and sometimes a chosen-part
list, a short list room or no room at all, so the overflow paths run too."""
import random, struct, sys

BASE, SIZE = 0x08000000, 0x04000000
base_path = sys.argv[1]
data = bytearray(open(base_path, 'rb').read())
assert data[:8] == b'D012STAT'
regs_at = 20
ram_at = 20 + 4 * 212 + 8

def ok(a): return BASE <= a < BASE + SIZE - 0x1000 and (a & 3) == 0
def u32(a): return struct.unpack_from('<I', data, ram_at + a - BASE)[0]
def u16(a): return struct.unpack_from('<H', data, ram_at + a - BASE)[0]
def s16(a): return struct.unpack_from('<h', data, ram_at + a - BASE)[0]
def w32(a, v): struct.pack_into('<I', data, ram_at + a - BASE, v & 0xFFFFFFFF)

def model_like(m):
    if not ok(m) or not ok(m + 96): return False
    parts, lists, n = u32(m + 12), u32(m + 84), u16(m + 88)
    if not (ok(parts) and ok(lists) and 0 < n <= 64 and ok(u32(m + 16)) and 0 < u16(m + 34) < 512): return False
    for k in range(n + u16(m + 90)):
        i = s16(lists + 2 * k)
        if not 0 <= i < 128: return False
        rec = parts + (i << 8)
        if not ok(rec) or u32(rec + 36) == 0 or not ok(u32(rec + 8)) or u16(rec + 24) > 64: return False
    return True

def models():
    found = []
    for a in range(0x08800000, BASE + SIZE - 0x1000, 4):
        if model_like(a): found.append(a)
    return found

if sys.argv[2] == '--list':
    ms = models()
    print(len(ms), 'models:', ' '.join('%08X' % a for a in ms[:40]))
    sys.exit(0)

out_path, seed = sys.argv[2], int(sys.argv[3])
rng = random.Random(seed)
ms = models()
assert ms, 'no models in this state'
m = rng.choice(ms)
flags = rng.choice([0xFFFF, 0xFFFF, 0x10F, 0x20F, 0x30F, 0x30A, 0x305, 0x100, 0x200 | rng.randrange(16), rng.randrange(0x400)])
chosen = count = stride = 0
sp = 0x09FBF900
if rng.random() < 0.2:   # a chosen-part list on the stack below
    count = rng.randrange(0, 6)
    stride = rng.choice([0, 2, 4])
    chosen = 0x09FBE000
    lists, n = u32(m + 84), u16(m + 88) + u16(m + 90)
    for k in range(max(count, 1) * max(stride, 2)):
        struct.pack_into('<h', data, ram_at + chosen + 2 * k - BASE, s16(lists + 2 * rng.randrange(n)))
# The library's list: room as captured, or short, or none (overflow paths).
lst = u32(0x09AF6830)
if ok(lst):
    r = rng.random()
    if r < 0.15: w32(lst + 12, u32(lst + 8) + rng.randrange(0, 600) * 4)
    elif r < 0.2: w32(lst + 12, u32(lst + 8))
regs = list(struct.unpack_from('<212I', data, regs_at))
regs[4], regs[5], regs[6], regs[7], regs[8] = m, flags, chosen, count, stride
regs[29], regs[31] = sp, 0x0886A518
regs[34] = 0x089B46F8
struct.pack_into('<I', data, 12, 0x089B46F8)   # the header's function
struct.pack_into('<212I', data, regs_at, *regs)
open(out_path, 'wb').write(data)
print('model %08X flags %X chosen %X count %d stride %d' % (m, flags, chosen, count, stride))

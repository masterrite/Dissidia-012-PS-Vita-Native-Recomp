#!/usr/bin/env python3
"""Random entry states for 0x088DBE64 (the sprite parts' animation walk), built on a captured state's RAM,
for difftest (parts_states.sh runs them).
usage: parts_states.py BASE_STATE OUT_STATE SEED   (SYN_DEBUG=1 prints where each structure went)
Writes a part tree (tracks, keys of every kind and flag, child lists two or three deep, quad lists and rects),
a record list near or at its 170 limit, a parent matrix or none, and the registers for a call."""
import random, struct, sys

BASE = 0x08000000
base_path, out_path, seed = sys.argv[1], sys.argv[2], int(sys.argv[3])
rng = random.Random(seed)
data = bytearray(open(base_path, 'rb').read())
hdr = 20
regs_at = hdr                     # gpr[32], hi, lo, pc, fpr[32], fcr31, vfpu[128], vfpu_ctrl[16]
ram_hdr = hdr + 4 * 212
ram_at = ram_hdr + 8
assert data[:8] == b'D012STAT'

def put(addr, fmt, *v):
    struct.pack_into('<' + fmt, data, ram_at + addr - BASE, *v)
def w32(a, v): put(a, 'I', v & 0xFFFFFFFF)
def w16(a, v): put(a, 'H', v & 0xFFFF)
def w8(a, v): put(a, 'B', v & 0xFF)
def wf(a, v): put(a, 'f', v)
def rand_bytes(a, n):
    for i in range(n): w8(a + i, rng.randrange(256))

def any_float(lo=-4.0, hi=4.0):
    k = rng.randrange(20)
    if k == 0: return 0.0
    if k == 1: return -0.0
    if k == 2: return 1.0
    if k == 3: return float(rng.randrange(-8, 9))
    return rng.uniform(lo, hi)

heap = [0x09A00000]
import os, inspect
def alloc(n, align=16):
    a = (heap[0] + align - 1) & ~(align - 1)
    heap[0] = a + n
    if os.environ.get('SYN_DEBUG'): print('alloc %08X +%d by %s' % (a, n, inspect.stack()[1].function))
    return a

time = rng.choice([0.0, 1.0, 2.5, 7.0, 12.0, 30.0, 59.5, 60.0, 99.0, rng.uniform(0, 120)])
n_rects = rng.randrange(0, 8)
n_quadlists = rng.randrange(0, 6)
n_children = rng.randrange(0, 5)
child_base = rng.randrange(1, 7)

obj = alloc(64)
table = alloc(64)
rand_bytes(obj, 64)
rand_bytes(table, 64)
w32(obj + 12, table)
w16(obj + 24, child_base)

# rects: (kind, offset) entries, 32-byte rects
rects = alloc(4 * max(n_rects, 1) + 32 * max(n_rects, 1))
for i in range(n_rects):
    w16(rects + 4 * i, 1 if rng.random() < 0.7 else rng.randrange(0, 4))
    off = 4 * n_rects + 32 * i
    w16(rects + 4 * i + 2, off)
    rand_bytes(rects + off, 32)
    wf(rects + off + 24, rng.choice([0.0, -0.0, 1.5, any_float()]))
    wf(rects + off + 28, rng.choice([0.0, 0.5, any_float()]))
w32(table + 0, rects)
w32(table + 32, n_rects)

# quad lists
qls = alloc(8 * max(n_quadlists, 1))
for i in range(n_quadlists):
    n = rng.randrange(0, 6)
    qs = alloc(10 * max(n, 1))
    rand_bytes(qs, 10 * max(n, 1))
    for q in range(n): w8(qs + 10 * q + 1, rng.randrange(0, n_rects + 2))
    w32(qls + 8 * i, n)
    w32(qls + 8 * i + 4, qs)
w32(table + 4, qls)
w32(table + 36, n_quadlists)

def make_key():
    k = alloc(112, 4)
    rand_bytes(k, 112)
    start = rng.choice([0, int(time) - 3, int(time), int(time) + 1, rng.randrange(-5, 120)])
    end = start + rng.choice([0, 1, 2, 5, 30, rng.randrange(-3, 60)])
    w16(k + 0, start)
    w16(k + 2, end if rng.random() < 0.85 else rng.choice([0, -1, 7]))
    w8(k + 5, rng.choice([1, 1, 2, 3, 8, 8, 0, 5]))
    flags = 0
    for bit, p in [(8, 0.3), (16, 0.3), (32, 0.3), (64, 0.2), (128, 0.2), (512, 0.4), (1024, 0.5), (1, 0.03)]:
        if rng.random() < p: flags |= bit
    w16(k + 6, flags | (rng.randrange(0, 64) << 10 if rng.random() < 0.1 else 0))
    for off in (8, 16, 20, 40, 44, 48, 52):
        wf(k + off, any_float())
    for off in range(12, 16, 2): w16(k + off, rng.randrange(-200, 200))
    for off in range(24, 36, 2): w16(k + off, rng.randrange(-200, 200))
    halfwords_from = 56 if rng.random() < 0.5 else 64
    for off in range(halfwords_from, 106, 2): w16(k + off, rng.randrange(-30, 30) if rng.random() < 0.8 else rng.randrange(-32768, 32768))
    if halfwords_from == 64: wf(k + 56, any_float()); wf(k + 60, any_float())   # the weights (else angle halfwords)
    if rng.random() < 0.3: w16(k + 64, 0)
    if rng.random() < 0.3: w16(k + 66, 0)
    return k

def make_list(depth, ids_from):
    lst = alloc(32)
    rand_bytes(lst, 32)
    ntracks = rng.randrange(1, 5)
    w8(lst + 0, ntracks)
    w16(lst + 2, rng.choice([1, 2, 10, -3, 0]))
    ents = alloc(8 * ntracks)
    w32(lst + 12, ents)
    for t in range(ntracks):
        e = ents + 8 * t
        nkeys = rng.randrange(1, 5)
        if rng.random() < 0.1: ident = 255
        elif depth < 3 and n_children and rng.random() < 0.35:
            ident = child_base + rng.randrange(ids_from, n_children) if ids_from < n_children else rng.randrange(0, child_base)
        else:
            ident = rng.randrange(0, child_base)
        w8(e + 0, ident)
        w8(e + 1, nkeys if rng.random() < 0.95 else 0)
        kb = alloc(2 * nkeys + 4, 4)
        w32(e + 4, kb)
        for i in range(nkeys):
            k = make_key()
            w16(kb + 2 * i, (k - kb) & 0xFFFF)
    return lst

# child lists first (each may only point at later ones)
children = alloc(28 * max(n_children, 1))
w32(table + 12, children)
w32(table + 44, n_children)
for i in range(n_children):
    sub = make_list(2, i + 1)
    # a child list's struct is 28 bytes in the table: copy the made list's first 28 bytes
    for b in range(28):
        w8(children + 28 * i + b, data[ram_at + sub - BASE + b])
top = make_list(1, 0)

# records
rl = alloc(32)
recs = alloc(80 * 172)
w32(0x089D7830, rl)
w32(rl + 16, recs)
w32(rl + 20, rng.choice([0, 0, 0, 100, 165, 168, 169, 170]))

parent = 0
if rng.random() < 0.6:
    parent = alloc(64)
    for i in range(16): wf(parent + 4 * i, any_float(-2, 2))

def wreg(i, v): struct.pack_into('<I', data, regs_at + 4 * i, v & 0xFFFFFFFF)
wreg(4, obj); wreg(5, top); wreg(6, parent); wreg(7, rng.randrange(1 << 32))
wreg(29, 0x09F00000 - 16 * rng.randrange(64))
wreg(34, 0x088DBE64)                       # pc
struct.pack_into('<f', data, regs_at + 4 * (35 + 12), time)   # f12
struct.pack_into('<I', data, 12, 0x088DBE64)                  # the function
ctrl_at = regs_at + 4 * (35 + 32 + 1 + 128)
if rng.random() < 0.05:
    struct.pack_into('<I', data, ctrl_at + 4 * rng.randrange(3), rng.randrange(1 << 20))
open(out_path, 'wb').write(data)
